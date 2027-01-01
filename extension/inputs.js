/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

/* Tells what kinds of devices the user has used lately. The desktop only tells
 * when it goes from one device to another, and never what was typed or where the
 * pointer went. */

import Clutter from 'gi://Clutter';
import GLib from 'gi://GLib';

/* A device that has been replaced by another one still counts for this long, so
 * that the list does not change all the time in normal use. */
const RECENT_MS = 60000;

/* The most trustworthy one first. */
const KINDS = ['keyboard', 'mouse', 'touchpad', 'touchscreen'];

const kindOf = device => {
    switch (device.get_device_type()) {
    case Clutter.InputDeviceType.KEYBOARD_DEVICE:
        return 'keyboard';
    case Clutter.InputDeviceType.TOUCHPAD_DEVICE:
        return 'touchpad';
    case Clutter.InputDeviceType.TOUCHSCREEN_DEVICE:
        return 'touchscreen';
    default:
        return 'mouse';
    }
};

const now = () => GLib.get_monotonic_time() / 1000;

export class RecentInputs {
    constructor(onChanged) {
        this._onChanged = onChanged;
        this._current = null;
        this._replaced = new Map(); /* When each kind was last used. */
        this._timer = 0;
        global.backend.connectObject('last-device-changed',
            (_backend, device) => this._onDevice(device), this);
    }

    _onDevice(device) {
        const kind = kindOf(device);
        if (kind === this._current)
            return;
        if (this._current)
            this._replaced.set(this._current, now());
        this._current = kind;
        this._stopTimer();
        this._timer = GLib.timeout_add(GLib.PRIORITY_DEFAULT, RECENT_MS, () => {
            this._timer = 0;
            this._replaced.clear();
            this._onChanged();
            return GLib.SOURCE_REMOVE;
        });
        this._onChanged();
    }

    /* Empty until the user has gone from one device to another. */
    get kinds() {
        const oldest = now() - RECENT_MS;
        return KINDS.filter(kind => kind === this._current ||
            this._replaced.get(kind) > oldest);
    }

    _stopTimer() {
        if (this._timer)
            GLib.source_remove(this._timer);
        this._timer = 0;
    }

    destroy() {
        this._stopTimer();
        global.backend.disconnectObject(this);
    }
}
