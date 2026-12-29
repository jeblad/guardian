#!/bin/sh
# SPDX-FileCopyrightText: 2026 John Erling Blad
# SPDX-License-Identifier: GPL-3.0-only
#
# Runs the service on a private bus, as a dry run, and controls it with
# guardianctl. The screen is never locked. Must be started by dbus-run-session.
set -eu
guardiand=$1 ctl="$2 --session-bus" token=$3
export LC_ALL=C.UTF-8

dir=$(mktemp -d "$PWD/service-test-XXXXXX")
pid=
cleanup() {
    [ -z "$pid" ] || kill "$pid" 2>/dev/null || :
    rm -f "$dir/key" "$dir/away" "$dir/log" \
        "$dir/state/key.state" "$dir/state/settings.conf"
    rmdir "$dir/state" "$dir"
}
trap cleanup EXIT

fail() { echo "failed: $*" >&2; cat "$dir/log" >&2; exit 1; }
# Waits up to 5 seconds for the status to contain a text.
expect_status() {
    for _ in $(seq 50); do
        case $($ctl status 2>&1) in *"$1"*) return 0 ;; esac
        sleep 0.1
    done
    fail "status without: $1"
}
expect_log() {
    for _ in $(seq 50); do
        ! grep -q "$1" "$dir/log" || return 0
        sleep 0.1
    done
    fail "log without: $1"
}
start() {
    "$guardiand" --session-bus --dry-run --state-dir "$dir/state" \
        >>"$dir/log" 2>&1 &
    pid=$!
}

mkdir -m 700 "$dir/state"
"$token" enroll "$dir/key" "$dir/state/key.state" >/dev/null
! $ctl status 2>/dev/null || fail "status without a service"

start
expect_status "not configured"
$ctl set key-file "$dir/key"
expect_status "The key is present."
$ctl set grace 1
expect_status "1 seconds"

# Invalid values are refused and change nothing.
! $ctl set grace 0 2>/dev/null || fail "grace 0 accepted"
! $ctl set grace 61 2>/dev/null || fail "grace 61 accepted"
! $ctl set key-file relative 2>/dev/null || fail "relative path accepted"
expect_status "1 seconds"

# Only one service at a time.
! "$guardiand" --session-bus --dry-run --state-dir "$dir/state" 2>/dev/null \
    || fail "a second service was started"

mv "$dir/key" "$dir/away"
expect_log "would have been locked"
expect_status "Waiting for the key."
mv "$dir/away" "$dir/key"
expect_status "The key is present."

$ctl set enabled no
expect_status "turned off"

# The settings survive a restart.
kill "$pid"
wait "$pid" 2>/dev/null || :
start
expect_status "turned off"
expect_status "1 seconds"
