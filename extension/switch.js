/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

/* Turns Guardian on and off from the quick settings, and shows an indicator
 * while it is on. The service decides: it locks the screen after a short pause,
 * and does not turn Guardian off before the user has unlocked it. */

import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import GObject from 'gi://GObject';
import Shell from 'gi://Shell';
import St from 'gi://St';
import {gettext as _} from 'resource:///org/gnome/shell/extensions/extension.js';
import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import * as PopupMenu from 'resource:///org/gnome/shell/ui/popupMenu.js';
import * as QuickSettings from 'resource:///org/gnome/shell/ui/quickSettings.js';

const BUS_NAME = 'io.github.jeblad.Guardian';
const BUS_PATH = '/io/github/jeblad/Guardian';
const SETTINGS_APP = 'io.github.jeblad.Guardian.Settings.desktop';
/* Long enough for the user to enter a password. */
const TIMEOUT_MS = 120000;

/* Follows the service. A service on the session bus is for development, and is
 * only used if there is none on the system bus. */
class Service {
    constructor(onChanged) {
        this._onChanged = onChanged;
        this._cancellable = new Gio.Cancellable();
        this._proxies = [null, null];
        this._connect(0, Gio.BusType.SYSTEM);
        this._connect(1, Gio.BusType.SESSION);
    }

    _connect(index, bus) {
        Gio.DBusProxy.new_for_bus(bus, Gio.DBusProxyFlags.DO_NOT_AUTO_START,
            null, BUS_NAME, BUS_PATH, BUS_NAME, this._cancellable,
            (_source, result) => {
                let proxy;
                try {
                    proxy = Gio.DBusProxy.new_for_bus_finish(result);
                } catch (error) {
                    if (!error.matches(Gio.IOErrorEnum,
                        Gio.IOErrorEnum.CANCELLED))
                        console.warn(`Guardian: ${error.message}`);
                    return;
                }
                this._proxies[index] = proxy;
                proxy.connectObject(
                    'g-properties-changed', () => this._onChanged(),
                    'notify::g-name-owner', () => this._onChanged(), this);
                this._onChanged();
            });
    }

    get _proxy() {
        return this._proxies.find(proxy => proxy?.g_name_owner) ?? null;
    }

    /* Null if the service is not running, or is too old. */
    get(name) {
        const value = this._proxy?.get_cached_property(name);
        return value?.is_of_type(new GLib.VariantType('b'))
            ? value.get_boolean() : null;
    }

    call(method, parameters) {
        this._proxy?.call(method, parameters, Gio.DBusCallFlags.NONE,
            TIMEOUT_MS, this._cancellable, (proxy, result) => {
                try {
                    proxy.call_finish(result);
                } catch (error) {
                    if (error.matches(Gio.IOErrorEnum,
                        Gio.IOErrorEnum.CANCELLED))
                        return;
                    console.warn(`Guardian: ${error.message}`);
                }
                /* Show what the service has, also if it refused. */
                this._onChanged();
            });
    }

    destroy() {
        this._cancellable.cancel();
        this._proxies.forEach(proxy => proxy?.disconnectObject(this));
        this._proxies = [];
    }
}

const GuardianToggle = GObject.registerClass(
class GuardianToggle extends QuickSettings.QuickMenuToggle {
    _init(service, icon) {
        super._init({title: _('Guardian'), gicon: icon, toggleMode: false});
        this._service = service;

        this.menu.setHeader(icon, _('Guardian'));
        /* The subsystems that can be turned off by themselves. */
        this._camera = new PopupMenu.PopupSwitchMenuItem(
            _('Camera (not in use yet)'), false);
        this._camera.insert_child_below(new St.Icon({
            style_class: 'popup-menu-icon',
            icon_name: 'camera-web-symbolic',
        }), this._camera.label);
        this._camera.connect('toggled', (_item, state) => {
            if (state !== this._service.get('Camera')) {
                this._service.call('Change', new GLib.Variant('(a{sv})',
                    [{Camera: new GLib.Variant('b', state)}]));
            }
        });
        this.menu.addMenuItem(this._camera);

        this.menu.addMenuItem(new PopupMenu.PopupSeparatorMenuItem());
        this._settings = this.menu.addAction(_('Guardian Settings'), () => {
            Main.overview.hide();
            Main.panel.closeQuickSettings();
            this._findApp()?.activate();
        });
        this.menu.connect('open-state-changed', (_menu, open) => {
            if (open)
                this._settings.setSensitive(this._findApp() !== null);
        });

        this.connect('clicked', () => {
            const enabled = this._service.get('Enabled');
            if (enabled !== null) {
                this._service.call('SetEnabled',
                    new GLib.Variant('(b)', [!enabled]));
            }
        });
    }

    _findApp() {
        return Shell.AppSystem.get_default().lookup_app(SETTINGS_APP);
    }

    update() {
        const enabled = this._service.get('Enabled');
        const switching = this._service.get('Switching') ?? false;

        this.checked = enabled ?? false;
        this.reactive = enabled !== null && !switching;
        this.menuEnabled = true;
        if (enabled === null)
            this.subtitle = _('Not running');
        else if (switching)
            this.subtitle = this._service.get('DryRun')
                ? _('Dry run: not locking') : _('Locking the screen');
        else
            this.subtitle = null;
        const camera = this._service.get('Camera');
        this._camera.setSensitive(camera !== null);
        this._camera.setToggleState(camera ?? false);
    }
});

export const GuardianIndicator = GObject.registerClass(
class GuardianIndicator extends QuickSettings.SystemIndicator {
    _init(directory) {
        super._init();
        const icon = Gio.icon_new_for_string(
            directory.resolve_relative_path('icons/guardian-symbolic.svg')
                .get_path());

        this._icon = this._addIndicator();
        this._icon.gicon = icon;
        this._icon.visible = false;
        this._service = new Service(() => this._update());
        this._toggle = new GuardianToggle(this._service, icon);
        this.quickSettingsItems.push(this._toggle);
        this._update();
        Main.panel.statusArea.quickSettings.addExternalIndicator(this);
    }

    _update() {
        this._icon.visible = this._service?.get('Enabled') ?? false;
        this._toggle?.update();
    }

    destroy() {
        this._service.destroy();
        this.quickSettingsItems.forEach(item => item.destroy());
        super.destroy();
    }
});
