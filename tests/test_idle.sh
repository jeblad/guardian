#!/bin/sh
# SPDX-FileCopyrightText: 2026 John Erling Blad
# SPDX-License-Identifier: GPL-3.0-only
#
# An inactive user is asked for a response before the desktop dims the screen, but
# not while a key is connected.
. "$(dirname "$0")/service_common.sh"
agent=$(dirname "$guardiand")/guardian-agent
fake=$(dirname "$guardiand")/../tests/fake_idle_monitor

mkdir -m 700 "$state"
mkdir "$usb" "$fido" "$away" "$usb/stick"
export XDG_CONFIG_HOME="$dir/config"
mkdir -p "$dir/config/glib-2.0/settings"
printf '[org/gnome/desktop/session]\nidle-delay=uint32 600\n' \
    >"$dir/config/glib-2.0/settings/keyfile"
watches() {
    for _ in $(seq 50); do
        [ "$(tail -n 1 "$dir/watches")" != "watch $1" ] || return 0
        sleep 0.1
    done
    cat "$dir/watches" >&2
    fail "expected a watch of $1 ms"
}

start
expect status "No keys are registered."
$ctl set hard-lock-seconds 1
$ctl add "$usb/stick" Stick
expect status "A key is connected."
"$fake" >"$dir/watches" &
fake_pid=$!
GSETTINGS_BACKEND=keyfile "$agent" --session-bus >>"$dir/log" 2>&1 &
agent_pid=$!
trap 'kill "$fake_pid" "$agent_pid" 2>/dev/null || :; cleanup' EXIT

# The time to answer, 45 seconds, is over when the screen is dimmed.
watches 555000
$ctl set answer-seconds 30
watches 570000
sleep 1.5
lacks status "asked for a response"

# The removed key locks the screen. Without a key, the user is asked.
mv "$usb/stick" "$away/stick"
expect_locks 1
expect status "asked for a response"

# Nobody is asked when Guardian is off.
$ctl off
expect status "Guardian is turned off."
sleep 1
lacks status "asked for a response"
