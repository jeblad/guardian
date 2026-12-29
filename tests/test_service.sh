#!/bin/sh
# SPDX-FileCopyrightText: 2026 John Erling Blad
# SPDX-License-Identifier: GPL-3.0-only
#
# Runs the service on a private bus, as a dry run, with directories in place of
# memory sticks. The screen is never locked. Must be started by
# dbus-run-session.
set -eu
guardiand=$1 ctl="$2 --session-bus"
export LC_ALL=C.UTF-8

dir=$(mktemp -d "$PWD/service-test-XXXXXX")
state=$dir/state usb=$dir/usb away=$dir/away
pid=
cleanup() {
    [ -z "$pid" ] || kill "$pid" 2>/dev/null || :
    case $dir in */service-test-??????) rm -r "$dir" ;; esac
}
trap cleanup EXIT

fail() { echo "failed: $*" >&2; $ctl status >&2; cat "$dir/log" >&2; exit 1; }
# Waits up to 5 seconds for the output of a command to contain a text.
expect() {
    for _ in $(seq 50); do
        case $($ctl "$1" 2>&1) in *"$2"*) return 0 ;; esac
        sleep 0.1
    done
    fail "$1 without: $2"
}
lacks() { case $($ctl "$1" 2>&1) in *"$2"*) fail "$1 with: $2" ;; esac; }
locks() { grep -c "would have been locked" "$dir/log" || :; }
expect_locks() {
    for _ in $(seq 50); do
        [ "$(locks)" != "$1" ] || return 0
        sleep 0.1
    done
    fail "expected $1 locks"
}
refused() { ! $ctl "$@" 2>/dev/null || fail "accepted: $*"; }
id_of() { $ctl status | awk -v name="$1" '$2 == name { print $1 }'; }
start() {
    "$guardiand" --session-bus --dry-run --state-dir "$state" \
        --simulate-drives "$usb" >>"$dir/log" 2>&1 &
    pid=$!
}

mkdir -m 700 "$state"
mkdir "$usb" "$away" "$usb/blue" "$usb/red"
refused status
start
expect status "Waiting for a memory key."
expect drives "$usb/red"

# Settings: invalid values are refused, and one of them refuses the whole call.
$ctl set hard-lock-seconds 1
refused set hard-lock-seconds 0
refused set hard-lock-seconds 61
! gdbus call --session --dest io.github.jeblad.Guardian \
    --object-path /io/github/jeblad/Guardian \
    --method io.github.jeblad.Guardian.Change \
    "{'HardLockSeconds': <uint32 9>, 'Unknown': <true>}" >/dev/null 2>&1 \
    || fail "unknown setting accepted"
expect status "hard locking: 1"

# Registration. Only listed drives can be used, and only once.
refused add "$away" Somewhere
refused add "$usb/blue" ""
$ctl add "$usb/blue" Blue
expect status "A memory key is connected."
lacks drives "$usb/blue"
refused add "$usb/blue" Again
$ctl add "$usb/red" Red
expect status "Red  SIM-red  Connected"
$ctl rename "$(id_of Red)" Ruby
expect status "Ruby  SIM-red  Connected"
refused rename 0123456789abcdef Nobody

# Only one service at a time.
! "$guardiand" --session-bus --dry-run --state-dir "$state" 2>/dev/null \
    || fail "a second service was started"

# The screen is locked only when the last key is gone.
mv "$usb/red" "$away/red"
sleep 2
[ "$(locks)" = 0 ] || fail "locked with a key connected"
mv "$usb/blue" "$away/blue"
expect_locks 1
expect status "Waiting for a memory key."

# A file with the right name is not enough.
mkdir "$usb/fake"
cp "$away/red/"guardian-*.key "$usb/fake/guardian-$(id_of Blue).key"
sleep 1
expect status "Waiting for a memory key."
rm -r "$usb/fake"

# Any registered key will do. A removed key is worthless, and removing it does
# not lock the screen.
mv "$away/red" "$usb/red"
expect status "A memory key is connected."
cp -r "$usb/red" "$away/copy"
$ctl remove "$(id_of Ruby)"
mv "$usb/red" "$away/red"
mv "$away/copy" "$usb/copy"
sleep 2
expect status "Waiting for a memory key."
[ "$(locks)" = 1 ] || fail "locked after a key was removed from the list"
lacks status Ruby

$ctl set memory-keys no
expect status "turned off"

# Everything survives a restart.
kill "$pid"
wait "$pid" 2>/dev/null || :
start
expect status "turned off"
expect status "hard locking: 1"
expect status "Blue"
