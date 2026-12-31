#!/bin/sh
# SPDX-FileCopyrightText: 2026 John Erling Blad
# SPDX-License-Identifier: GPL-3.0-only
#
# Turning Guardian on and off.
. "$(dirname "$0")/service_common.sh"

mkdir -m 700 "$state"
mkdir "$usb" "$away" "$fido" "$usb/copy"
start
expect status "No keys are registered."

# Turning Guardian off: the screen is locked once, and it then takes effect. A key
# that disappears and a question no longer lock the screen.
$ctl set hard-lock-seconds 1
$ctl add "$usb/copy" Last
expect status "A key is connected."
refused on
$ctl off
expect status "The screen will be locked."
lacks status "Guardian is turned off."
refused off
expect_locks 1
expect status "Guardian is turned off."
lacks status "The screen will be locked."
refused ask
mv "$usb/copy" "$away/last"
sleep 2
[ "$(locks)" = 1 ] || fail "locked while turned off"

# It stays off after a restart.
kill "$pid"
wait "$pid" 2>/dev/null || :
start
expect status "Guardian is turned off."

# Several changes share one lock, and take effect together.
$ctl on
$ctl camera off
expect status "Guardian is turned off."
lacks status "The camera is turned off."
expect_locks 2
expect status "The camera is turned off."
lacks status "Guardian is turned off."
sleep 1
[ "$(locks)" = 2 ] || fail "more than one lock for two changes"
mv "$away/last" "$usb/last"
expect status "A key is connected."

# A change that is taken back also locks, but changes nothing.
$ctl off
$ctl on
expect_locks 3
expect status "A key is connected."
mv "$usb/last" "$away/last"
expect_locks 4
refused camera maybe
