#!/bin/sh
# SPDX-FileCopyrightText: 2026 John Erling Blad
# SPDX-License-Identifier: GPL-3.0-only
#
# The list of cameras that may be used.
. "$(dirname "$0")/service_common.sh"

cameras=$dir/cameras
start_options="--simulate-cameras $cameras"
mkdir -m 700 "$state"
mkdir "$usb" "$away" "$fido" "$cameras"
echo 046d:0001:A1 >"$cameras/Desk"
echo 046d:0001:B2 >"$cameras/Lid"
start

# Only a connected camera can be added, and only once.
expect devices "camera  $cameras/Desk"
refused add "$cameras/Missing" Missing
refused add "$cameras/Desk" ""
$ctl add "$cameras/Desk" Desk
expect status "Desk  046d:0001:A1  Connected"
lacks devices "$cameras/Desk"
expect devices "$cameras/Lid"
refused add "$cameras/Desk" Again

# A camera is not a key.
expect status "No keys are registered."
lacks status "A key is connected."

# It is the same camera in another place, but another camera in the same place is
# not.
mv "$cameras/Desk" "$cameras/Moved"
expect status "Desk  046d:0001:A1  Connected"
lacks devices "$cameras/Moved"
mv "$cameras/Moved" "$away/Desk"
expect status "Desk  046d:0001:A1  Not connected"
echo 046d:0001:C3 >"$cameras/Moved"
expect devices "$cameras/Moved"
expect status "Desk  046d:0001:A1  Not connected"

$ctl rename "$(id_of Desk)" Office
kill "$pid"
wait "$pid" 2>/dev/null || :
start
expect status "Office  046d:0001:A1  Not connected"
mv "$away/Desk" "$cameras/Desk"
expect status "Office  046d:0001:A1  Connected"

# Removing a camera does not stop a lock that is about to happen.
mkdir "$usb/blue"
expect devices "$usb/blue"
$ctl set hard-lock-seconds 2
$ctl add "$usb/blue" Blue
mv "$usb/blue" "$away/blue"
expect status "The screen is about to be locked."
$ctl remove "$(id_of Office)"
expect_locks 1
lacks status "Office"
expect devices "$cameras/Desk"
