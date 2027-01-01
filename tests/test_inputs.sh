#!/bin/sh
# SPDX-FileCopyrightText: 2026 John Erling Blad
# SPDX-License-Identifier: GPL-3.0-only
#
# The list of keyboards and mice that may be used.
. "$(dirname "$0")/service_common.sh"

inputs=$dir/inputs
start_options="--simulate-inputs $inputs"
mkdir -m 700 "$state"
mkdir "$usb" "$away" "$fido" "$inputs"
echo USB:046d:0001::keyboard+mouse >"$inputs/Receiver"
echo USB:046d:0002::mouse >"$inputs/Rodent"
start

expect devices "input  $inputs/Receiver"
$ctl add "$inputs/Receiver" Desk
$ctl add "$inputs/Rodent" Mouse
expect status "Keyboard and mouse  Connected"
expect status "0002::mouse  Mouse  Connected"
lacks devices "$inputs/"
refused add "$inputs/Rodent" Again

# They are neither keys nor cameras.
expect status "No keys are registered."
lacks status "A key is connected."

# A mouse that also becomes a keyboard is not the one that was approved.
echo USB:046d:0002::keyboard+mouse >"$inputs/Rodent"
expect status "0002::mouse  Mouse  Not connected"
expect devices "$inputs/Rodent"

$ctl rename "$(id_of Mouse)" Old
kill "$pid"
wait "$pid" 2>/dev/null || :
start
expect status "Old  USB:046d:0002::mouse  Mouse  Not connected"
expect status "Keyboard and mouse  Connected"
$ctl remove "$(id_of Old)"
lacks status "Old"
