/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

/* Turns Guardian on and off from the quick settings, and shows an indicator
 * while it is on. The service decides: it locks the screen after a short pause,
 * and all changes take effect when the user has unlocked it. The buttons show
 * how it will be then, and the indicator how it is now. */

import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import GObject from 'gi://GObject';
import Shell from 'gi://Shell';
import {gettext as _} from 'resource:///org/gnome/shell/extensions/extension.js';
import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import * as PopupMenu from 'resource:///org/gnome/shell/ui/popupMenu.js';
import * as QuickSettings from 'resource:///org/gnome/shell/ui/quickSettings.js';

const BUS_NAME = 'io.github.jeblad.Guardian';
const BUS_PATH = '/io/github/jeblad/Guardian';
const SETTINGS_APP = 'io.github.jeblad.Guardian.Settings.desktop';
/* See GUARDIAN_KEYS_TYPE in src/bus/names.h. */
const KEYS_TYPE = 'a(ssssxbbb)';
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

    /* The kinds of keys that are connected. */
    get keys() {
        const value = this._proxy?.get_cached_property('Keys');
        if (!value?.is_of_type(new GLib.VariantType(KEYS_TYPE)))
            return [];
        return value.deepUnpack()
            .filter(([, , , , , connected]) => connected)
            .map(([kind]) => kind);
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

/* What does most to keep the screen unlocked. */
const mainSource = (keys, inputs) => {
    if (keys.includes('security'))
        return _('Security key');
    if (keys.includes('memory'))
        return _('Memory key');
    switch (inputs[0]) {
    case 'keyboard': return _('Keyboard');
    case 'mouse': return _('Mouse');
    case 'touchpad': return _('Touchpad');
    case 'touchscreen': return _('Touchscreen');
    default: return _('Keyboard or mouse');
    }
};

const GuardianToggle = GObject.registerClass(
class GuardianToggle extends QuickSettings.QuickMenuToggle {
    _init(service, inputs, icon) {
        super._init({title: _('Guardian'), gicon: icon, toggleMode: false});
        this._service = service;
        this._inputs = inputs;

        this.menu.setHeader(icon, _('Guardian'));
        /* The subsystems that can be turned off by themselves. A click changes
         * the state, and a check mark shows that it is on. */
        this._camera = new PopupMenu.PopupImageMenuItem(
            _('Camera'), 'camera-web-symbolic');
        this._camera.connect('activate', () => {
            const camera = this._service.get('CameraNext');
            if (camera !== null) {
                this._service.call('SetCamera',
                    new GLib.Variant('(b)', [!camera]));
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
            const enabled = this._service.get('EnabledNext');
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
        const enabled = this._service.get('EnabledNext');
        const switching = this._service.get('Switching') ?? false;

        this.checked = enabled ?? false;
        this.reactive = enabled !== null;
        this.menuEnabled = true;
        if (enabled === null)
            this.subtitle = _('Not running');
        else if (switching)
            this.subtitle = this._service.get('DryRun')
                ? _('Dry run') : _('Locking');
        else if (!enabled)
            this.subtitle = null;
        else if (this._service.get('Armed') && !this._service.get('KeyPresent'))
            this.subtitle = _('Locking');
        else
            this.subtitle = mainSource(this._service.keys, this._inputs.kinds);
        const camera = this._service.get('CameraNext');
        this._camera.setSensitive(camera !== null);
        this._camera.setOrnament(camera
            ? PopupMenu.Ornament.CHECK : PopupMenu.Ornament.NONE);
    }
});

export const GuardianIndicator = GObject.registerClass(
class GuardianIndicator extends QuickSettings.SystemIndicator {
    _init(directory, inputs) {
        super._init();
        const icon = Gio.icon_new_for_string(
            directory.resolve_relative_path('icons/guardian-symbolic.svg')
                .get_path());

        this._icon = this._addIndicator();
        this._icon.gicon = icon;
        this._icon.visible = false;
        this._service = new Service(() => this.update());
        this._toggle = new GuardianToggle(this._service, inputs, icon);
        /* When the shell stops, this is destroyed before the indicator. */
        this._toggle.connect('destroy', () => {
            this._toggle = null;
        });
        this.quickSettingsItems.push(this._toggle);
        this.update();
        /* A signal, since the shell can destroy this without calling destroy(). */
        this.connect('destroy', () => {
            this._service.destroy();
            this._service = null;
            this._toggle?.destroy();
        });
        Main.panel.statusArea.quickSettings.addExternalIndicator(this);
    }

    update() {
        this._icon.visible = this._service?.get('Enabled') ?? false;
        this._toggle?.update();
    }
});
