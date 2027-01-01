# SPDX-FileCopyrightText: 2026 John Erling Blad
# SPDX-License-Identifier: GPL-3.0-only
#
# Included by the tests that run the service. It runs on a private bus, as a dry
# run, with directories in place of memory sticks and files in place of security
# keys. The screen is never locked. The tests must be started by dbus-run-session.
set -eu
guardiand=$1 ctl="$2 --session-bus"
export LC_ALL=C.UTF-8

dir=$(mktemp -d "$PWD/service-test-XXXXXX")
state=$dir/state usb=$dir/usb away=$dir/away fido=$dir/fido
pid= monitor=
cleanup() {
    [ -z "$monitor" ] || kill "$monitor" 2>/dev/null || :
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
        --simulate-drives "$usb" \
        --simulate-security-keys "$fido" ${start_options:-} >>"$dir/log" 2>&1 &
    pid=$!
}
