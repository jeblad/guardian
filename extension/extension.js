/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

/* Shows a message for guardian-agent, and tells what became of it. It knows
 * nothing about Guardian beyond that: the texts and times come from the agent,
 * and guardiand locks the screen whether or not this works. */

import Clutter from 'gi://Clutter';
import Gio from 'gi://Gio';
import GLib from 'gi://GLib';
import Pango from 'gi://Pango';
import St from 'gi://St';

import {Extension} from 'resource:///org/gnome/shell/extensions/extension.js';
import * as Main from 'resource:///org/gnome/shell/ui/main.js';
import {RecentInputs} from './inputs.js';
import {GuardianIndicator} from './switch.js';

const BUS_NAME = 'io.github.jeblad.Guardian.Notice';
const BUS_PATH = '/io/github/jeblad/Guardian/Notice';

/* Show: the parts of the text, each with its kind, "text" or "source", and a
 * hint about what to do, where the user looks as parts of the width and height of the
 * screen (negative if not known), and the time in milliseconds, both until the
 * ring appears and in all. A new message replaces the previous one. A message
 * that can be browsed has two arrows instead of the ring. The last two arguments
 * tell which of them can be used. Browsed tells which one was clicked, and the
 * message stays until it is replaced. A message with a ring stays when the time
 * is over, since the screen is dimmed then, and goes away with Cancel.
 * Closed: the reason is "clicked", "expired" or "cancelled".
 * Inputs: the kinds of devices that were used lately, such as "mouse". */
const INTERFACE = `<node><interface name="${BUS_NAME}">
  <method name="Show">
    <arg name="parts" type="a(ss)" direction="in"/>
    <arg name="hint" type="s" direction="in"/>
    <arg name="x" type="d" direction="in"/>
    <arg name="y" type="d" direction="in"/>
    <arg name="quiet" type="u" direction="in"/>
    <arg name="total" type="u" direction="in"/>
    <arg name="browse" type="b" direction="in"/>
    <arg name="previous" type="b" direction="in"/>
    <arg name="next" type="b" direction="in"/>
    <arg name="id" type="u" direction="out"/>
  </method>
  <method name="Cancel"><arg name="id" type="u" direction="in"/></method>
  <signal name="Browsed">
    <arg name="id" type="u"/>
    <arg name="forward" type="b"/>
  </signal>
  <signal name="Closed">
    <arg name="id" type="u"/>
    <arg name="reason" type="s"/>
  </signal>
  <property name="Inputs" type="as" access="read"/>
</interface></node>`;

const MARGIN = 48;
const VARIATION = 120; /* The place is moved by up to this many pixels. */
const FRAME_MS = 50;
/* How long a message with a ring may stay after the time is over. */
const STAY_MS = 30000;
const RING_WIDTH = 5;

const now = () => GLib.get_monotonic_time() / 1000;

class Notice {
    /* The arrows are null if it is a message that cannot be browsed. The anchor
     * is that of the message it replaces, or null for a new place. */
    constructor(parts, hint, x, y, quiet, total, arrows, anchor, onClosed) {
        this._start = now();
        this._quiet = Math.min(quiet, total);
        this._total = total;
        this._onClosed = onClosed;

        /* Reactive, so that it takes the clicks on itself. It never takes the
         * keyboard focus, so the user can keep typing. */
        this._actor = new St.BoxLayout({
            style_class: arrows
                ? 'guardian-notice guardian-notice-browse' : 'guardian-notice',
            reactive: true,
            track_hover: true,
        });
        const texts = new St.BoxLayout({
            style_class: 'guardian-notice-texts',
            orientation: Clutter.Orientation.VERTICAL,
            y_align: Clutter.ActorAlign.CENTER,
            x_expand: true,
        });
        for (const [kind, text] of [...parts, ['hint', hint]]) {
            const label = new St.Label({
                text,
                style_class: `guardian-notice-${kind}`,
            });
            label.clutter_text.line_wrap = true;
            label.clutter_text.ellipsize = Pango.EllipsizeMode.NONE;
            texts.add_child(label);
        }
        this._actor.add_child(texts);
        if (arrows)
            this._addArrows(arrows);
        else
            this._addRing();

        for (const signal of ['button-release-event', 'touch-event']) {
            this._actor.connect(signal, (_actor, event) => {
                /* The arrows handle their own clicks. */
                if (this._arrows?.contains(global.stage.get_event_actor(event)))
                    return Clutter.EVENT_PROPAGATE;
                if (event.type() === Clutter.EventType.BUTTON_RELEASE ||
                    event.type() === Clutter.EventType.TOUCH_END)
                    this.close('clicked');
                return Clutter.EVENT_STOP;
            });
        }

        Main.layoutManager.addTopChrome(this._actor);
        if (anchor)
            this._placeAt(anchor);
        else
            this._place(x, y);
        this._timer = GLib.timeout_add(GLib.PRIORITY_DEFAULT, FRAME_MS, () => {
            const time = now() - this._start;
            /* Nobody may be left to cancel it. */
            const end = this._ring ? this._total + STAY_MS : this._total;
            if (time >= end) {
                this._timer = 0;
                this.close('expired');
                return GLib.SOURCE_REMOVE;
            }
            if (time >= this._quiet)
                this._ring?.queue_repaint();
            return GLib.SOURCE_CONTINUE;
        });
    }

    _addRing() {
        /* It has its place from the start, so that nothing moves. */
        this._ring = new St.DrawingArea({
            style_class: 'guardian-notice-ring',
            y_align: Clutter.ActorAlign.CENTER,
        });
        this._ring.connect('repaint', () => this._drawRing());
        this._actor.add_child(this._ring);
    }

    _addArrows({previous, next, onBrowsed}) {
        /* Reactive, so that a click on an arrow that cannot be used does not
         * reach the message and close it. */
        this._arrows = new St.BoxLayout({
            style_class: 'guardian-notice-arrows',
            reactive: true,
            y_expand: true,
        });
        for (const [icon, usable, forward] of [
            ['go-previous-symbolic', previous, false],
            ['go-next-symbolic', next, true],
        ]) {
            const button = new St.Button({
                style_class: 'guardian-notice-arrow',
                child: new St.Icon({icon_name: icon, icon_size: 16}),
                reactive: usable,
                opacity: usable ? 255 : 80,
                can_focus: false,
            });
            button.connect('clicked', () => onBrowsed(forward));
            this._arrows.add_child(button);
        }
        this._actor.add_child(this._arrows);
    }

    /* The corner of the message that is nearest to a corner of the screen. The
     * messages that replace it grow from there, so that the arrows stay where
     * they are while the user browses. */
    get anchor() {
        return this._arrows ? this._anchor : null;
    }

    _placeAt(anchor) {
        const [, width] = this._actor.get_preferred_width(-1);
        const [, height] = this._actor.get_preferred_height(width);
        const {x, y, right, bottom} = anchor;

        /* Otherwise there is no room for the lines that are wrapped. */
        this._actor.set_size(width, height);
        this._actor.set_position(
            right ? x - width : x, bottom ? y - height : y);
        if (this._arrows) {
            this._arrows.y_align =
                bottom ? Clutter.ActorAlign.END : Clutter.ActorAlign.START;
        }
        this._anchor = anchor;
    }

    /* In the corner that is farthest from where the user looks. As long as that
     * is not known, the pointer has to do. */
    _place(x, y) {
        let area = Main.layoutManager.getWorkAreaForMonitor(
            Main.layoutManager.primaryIndex);
        if (x < 0 || y < 0) {
            const [pointerX, pointerY] = global.get_pointer();
            area = Main.layoutManager.getWorkAreaForMonitor(
                Main.layoutManager.currentMonitor.index);
            x = (pointerX - area.x) / area.width;
            y = (pointerY - area.y) / area.height;
        }
        const [, width] = this._actor.get_preferred_width(-1);
        const [, height] = this._actor.get_preferred_height(width);
        const edge = (look, start, size, own) => {
            const room = Math.max(size - own, 0);
            const inset = Math.min(
                MARGIN + Math.random() * VARIATION, room / 2);
            return Math.round(
                look < 0.5 ? start + size - inset : start + inset);
        };
        this._placeAt({
            x: edge(x, area.x, area.width, width),
            y: edge(y, area.y, area.height, height),
            right: x < 0.5,
            bottom: y < 0.5,
        });
    }

    _drawRing() {
        const context = this._ring.get_context();
        const [width, height] = this._ring.get_surface_size();
        const time = now() - this._start;
        const left = (this._total - time) / (this._total - this._quiet);

        if (time >= this._quiet && left > 0) {
            context.setSourceRGBA(1, 1, 1, 1);
            context.setLineWidth(RING_WIDTH);
            /* Empties clockwise from the top. */
            context.arcNegative(width / 2, height / 2,
                (Math.min(width, height) - RING_WIDTH) / 2,
                -Math.PI / 2, -Math.PI / 2 - 2 * Math.PI * Math.min(left, 1));
            context.stroke();
        }
        context.$dispose();
    }

    close(reason) {
        if (!this._actor)
            return;
        if (this._timer)
            GLib.source_remove(this._timer);
        this._timer = 0;
        this._actor.destroy();
        this._actor = null;
        this._onClosed(reason);
    }
}

export default class GuardianExtension extends Extension {
    enable() {
        this._id = 0;
        this._object = Gio.DBusExportedObject.wrapJSObject(INTERFACE, this);
        this._object.export(Gio.DBus.session, BUS_PATH);
        this._owner = Gio.bus_own_name_on_connection(
            Gio.DBus.session, BUS_NAME, Gio.BusNameOwnerFlags.NONE, null, null);
        this._inputs = new RecentInputs(() => {
            this._object.emit_property_changed(
                'Inputs', new GLib.Variant('as', this.Inputs));
            this._indicator.update();
        });
        this._indicator = new GuardianIndicator(this.dir, this._inputs);
    }

    /* Also called when the screen is locked. */
    disable() {
        this._indicator.destroy();
        this._indicator = null;
        this._inputs.destroy();
        this._inputs = null;
        this._notice?.close('cancelled');
        Gio.bus_unown_name(this._owner);
        this._owner = 0;
        this._object.unexport();
        this._object = null;
    }

    get Inputs() {
        return this._inputs?.kinds ?? [];
    }

    Show(parts, hint, x, y, quiet, total, browse, previous, next) {
        const anchor = browse ? this._notice?.anchor : null;
        this._notice?.close('cancelled');
        const id = ++this._id;
        const onClosed = reason => {
            this._notice = null;
            this._object.emit_signal('Closed',
                new GLib.Variant('(us)', [id, reason]));
        };
        const onBrowsed = forward => this._object.emit_signal('Browsed',
            new GLib.Variant('(ub)', [id, forward]));
        this._notice = new Notice(
            parts, hint, x, y, quiet, total,
            browse ? {previous, next, onBrowsed} : null, anchor, onClosed);
        return id;
    }

    Cancel(id) {
        if (id === this._id)
            this._notice?.close('cancelled');
    }
}
