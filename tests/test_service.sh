#!/bin/sh
# SPDX-FileCopyrightText: 2026 John Erling Blad
# SPDX-License-Identifier: GPL-3.0-only
#
# Settings, keys, hard locking and soft locking.
. "$(dirname "$0")/service_common.sh"

mkdir -m 700 "$state"
mkdir "$usb" "$away" "$fido" "$usb/blue" "$usb/red"
refused status
start
expect status "No keys are registered."
expect devices "$usb/red"

# Settings: invalid values are refused, and one of them refuses the whole call.
$ctl set hard-lock-normal 1
refused set hard-lock-normal 0
refused set hard-lock-normal 31
refused set hard-lock quick
! gdbus call --session --dest io.github.jeblad.Guardian \
    --object-path /io/github/jeblad/Guardian \
    --method io.github.jeblad.Guardian.Change \
    "{'HardLockNormal': <uint32 9>, 'Unknown': <true>}" >/dev/null 2>&1 \
    || fail "unknown setting accepted"
expect status "hard locking: 1"

# The choice and the normal time are independent of each other.
$ctl set hard-lock slow
expect status "hard locking: 2"
$ctl set hard-lock-normal 10
expect status "hard locking: 20"
$ctl set hard-lock fast
expect status "hard locking: 5"
$ctl set hard-lock normal
$ctl set hard-lock-normal 1

# A recovery code is not valid until the user has confirmed that it is stored.
expect status "There is no recovery code."
! $ctl new-recovery-code </dev/null >/dev/null 2>&1 || fail "unconfirmed code"
lacks status "valid recovery code"
code=$(echo | $ctl new-recovery-code 2>/dev/null)
expect status "There is a valid recovery code."
! grep -rq "$code" "$state" "$dir/log" || fail "the recovery code was stored"
! gdbus call --session --dest io.github.jeblad.Guardian \
    --object-path /io/github/jeblad/Guardian \
    --method io.github.jeblad.Guardian.ConfirmRecoveryCode "$code" \
    >/dev/null 2>&1 || fail "another program confirmed a code"

# Registration. Only listed drives can be used, and only once.
refused add "$away" Somewhere
refused add "$usb/blue" ""
$ctl add "$usb/blue" Blue
expect status "A key is connected."
lacks devices "$usb/blue"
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
expect status "Waiting for a key."

# A file with the right name is not enough.
mkdir "$usb/fake"
cp "$away/red/"guardian-*.key "$usb/fake/guardian-$(id_of Blue).key"
sleep 1
expect status "Waiting for a key."
rm -r "$usb/fake"

# Any registered key will do. A removed key is worthless, and removing it does
# not lock the screen.
mv "$away/red" "$usb/red"
expect status "A key is connected."
cp -r "$usb/red" "$away/copy"
$ctl remove "$(id_of Ruby)"
mv "$usb/red" "$away/red"
mv "$away/copy" "$usb/copy"
sleep 2
expect status "Waiting for a key."
[ "$(locks)" = 1 ] || fail "locked after a key was removed from the list"
lacks status Ruby

# A security key, registered without and with its PIN. A wrong PIN is refused.
gdbus monitor --session --dest io.github.jeblad.Guardian >"$dir/signals" &
monitor=$!
sleep 0.5
echo one >"$fido/one"
echo two >"$fido/two"
expect devices "security  $fido/two"
# Programs that only listen must also be told, once the key has been checked.
sleep 1
kill "$monitor"
grep "'Devices'" "$dir/signals" | grep -q "$fido/two" || fail "device not announced"
$ctl add "$fido/one" Plain
expect status "Plain  SIM  Connected"
expect status "Connected  Presence"

# A PIN is refused if it could be taken for a password.
$ctl set password-length 0
expect status "until the minimum password length is set"
! echo 1234 | $ctl --pin add "$fido/two" Pin 2>"$dir/error" || fail "no limit"
grep -q "Set the minimum password length" "$dir/error" || fail "no limit reported"
refused set password-length 4
$ctl set password-length 5
! echo 12345 | $ctl --pin add "$fido/two" Pin 2>"$dir/error" || fail "long PIN"
grep -q "as long as a password" "$dir/error" || fail "long PIN not reported"
! echo 9999 | $ctl --pin add "$fido/two" Pin 2>"$dir/error" \
    || fail "wrong PIN accepted"
grep -q "PIN is wrong" "$dir/error" || fail "wrong PIN not reported"
! $ctl --pin add "$fido/two" Pin </dev/null 2>/dev/null || fail "no PIN accepted"
lacks status "Pin  SIM"
echo 1234 | $ctl --pin add "$fido/two" Pin
expect status "Pin  SIM  Connected  Verification"
expect status "A key is connected."
! grep -rq 1234 "$state" "$dir/log" || fail "the PIN was stored"

# Check bits are only made when the user has chosen them.
! grep -rq pin-salt "$state" || fail "unwanted check bits"
$ctl remove "$(id_of Pin)"
$ctl set recognize-pin bits
expect status "recognized by check bits"
expect devices "$fido/two"
echo 1234 | $ctl --pin add "$fido/two" Pin
expect status "Pin  SIM  Connected  Verification"
grep -rq pin-salt "$state/security-keys" || fail "no check bits"

# Another key in the same place is not accepted.
mv "$fido/one" "$fido/two" "$away"
expect_locks 2
echo three >"$fido/one"
sleep 1
expect status "Waiting for a key."
rm "$fido/one"
mv "$away/two" "$fido/two"
expect status "A key is connected."

# Everything survives a restart.
kill "$pid"
wait "$pid" 2>/dev/null || :
start
expect status "A key is connected."
expect status "hard locking: 1"
expect status "Blue"
expect status "Pin  SIM  Connected  Verification"
expect status "There is a valid recovery code."
expect status "recognized by check bits"

# A stick that is only a key is ejected when it has been checked, and holds the
# session open until it is pulled out. It is left alone if it is mounted again.
refused only-key "$(id_of Pin)" on
refused only-key 0123456789abcdef on
$ctl only-key "$(id_of Blue)" on
expect status "Only a key"
mv "$away/blue" "$usb/blue"
expect status "Blue  SIM-blue  Connected"
for _ in $(seq 30); do [ ! -e "$usb/blue/.ejected" ] || break; sleep 0.1; done
[ -e "$usb/blue/.ejected" ] || fail "not ejected"
sleep 1
expect status "Blue  SIM-blue  Connected"
rm "$usb/blue/.ejected"
sleep 1
[ ! -e "$usb/blue/.ejected" ] || fail "ejected again"
lacks devices "$usb/blue"
mv "$usb/blue" "$away/blue"
for _ in $(seq 30); do
    case $($ctl status) in *"Blue  SIM-blue  Connected"*) sleep 0.1 ;; *) break ;; esac
done
lacks status "Blue  SIM-blue  Connected"

# Without registered keys, there is nothing to lock for.
for name in Blue Plain Pin; do $ctl remove "$(id_of $name)"; done
expect status "No keys are registered."
sleep 2
[ "$(locks)" = 2 ] || fail "locked after the last key was removed from the list"

# Soft locking: an answer in time prevents the lock, and none leads to it.
answer() {
    gdbus call --session --dest io.github.jeblad.Guardian \
        --object-path /io/github/jeblad/Guardian \
        --method io.github.jeblad.Guardian.Answer >/dev/null 2>&1
}
refused set answer-normal 9
$ctl set answer-normal 10
$ctl set answer-time fast
! answer || fail "answered without a question"
$ctl ask
expect status "asked for a response"
answer || fail "the answer was refused"
lacks status "asked for a response"
$ctl ask
# 5 seconds to answer, and 10 while the screen is dimmed.
sleep 13
[ "$(locks)" = 2 ] || fail "locked before the time was up"
expect_locks 3
sleep 1
[ "$(locks)" = 3 ] || fail "locked more than once"
lacks status "asked for a response"
! answer || fail "answered too late"
