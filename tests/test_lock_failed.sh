#!/bin/sh
# SPDX-FileCopyrightText: 2026 John Erling Blad
# SPDX-License-Identifier: GPL-3.0-only
#
# The user is told when the screen could not be locked, and why. Nothing receives
# the messages here, so they are read from the bus.
. "$(dirname "$0")/service_common.sh"
agent=$(dirname "$guardiand")/guardian-agent
fake=$(dirname "$guardiand")/../tests/fake_session_manager

mkdir -m 700 "$state"
mkdir "$usb" "$fido"
start_options=--simulate-lock-failure
export XDG_CONFIG_HOME="$dir/config"
mkdir -p "$dir/config/glib-2.0/settings"
printf '[org/gnome/desktop/lockdown]\ndisable-lock-screen=true\n' \
    >"$dir/config/glib-2.0/settings/keyfile"

dbus-monitor "interface='org.freedesktop.Notifications'" >"$dir/messages" &
monitor=$!
"$fake" &
fake_pid=$!
start
expect status "No keys are registered."
# Two agents: locking is turned off for one of them, and not for the other.
GSETTINGS_BACKEND=keyfile "$agent" --session-bus >>"$dir/log" 2>&1 &
agent_pid=$!
GSETTINGS_BACKEND=memory "$agent" --session-bus >>"$dir/log" 2>&1 &
agent2_pid=$!
trap 'kill "$fake_pid" "$agent_pid" "$agent2_pid" 2>/dev/null || :; cleanup' EXIT
sleep 0.5

# The attempts last 10 seconds. The change is then discarded.
$ctl off
for _ in $(seq 180); do
    case $($ctl status) in *"could not be locked"*) break ;; esac
    sleep 0.1
done
expect status "could not be locked the last time"
lacks status "Guardian is turned off."
for _ in $(seq 30); do
    if grep -q "turned off in the desktop" "$dir/messages" \
        && grep -q "Kept awake by: Player &lt;b&gt; (Playing nothing much)\"" \
            "$dir/messages"; then
        exit 0
    fi
    sleep 0.1
done
cat "$dir/messages" >&2
fail "the user was not told why"
