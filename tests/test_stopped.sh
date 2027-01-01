#!/bin/sh
# SPDX-FileCopyrightText: 2026 John Erling Blad
# SPDX-License-Identifier: GPL-3.0-only
#
# The screen is locked when the service has stopped, but only once if it keeps
# failing, and not if Guardian is turned off. A stand-in replaces loginctl.
. "$(dirname "$0")/service_common.sh"
stopped=$3

mkdir -m 700 "$state"
mkdir "$usb" "$fido" "$dir/bin" "$dir/run"
export RUNTIME_DIRECTORY="$dir/run"
marker=$dir/run/no-lock-on-stop
printf '#!/bin/sh\necho "$*" >>"%s"\n' "$dir/calls" >"$dir/bin/loginctl"
chmod +x "$dir/bin/loginctl"
after_stop() { PATH="$dir/bin:$PATH" sh "$stopped"; }
calls() { grep -cx lock-sessions "$dir/calls" 2>/dev/null || :; }

# The first stop locks, and the next ones do not.
after_stop
[ "$(calls)" = 1 ] || fail "not locked"
after_stop
[ "$(calls)" = 1 ] || fail "locked again"

# A service that has just started has not proved that it works.
start
expect status "No keys are registered."
sleep 1
[ -e "$marker" ] || fail "the marker was removed too early"

# If the lock fails, the next stop tries again.
rm "$marker"
printf '#!/bin/sh\nexit 1\n' >"$dir/bin/loginctl"
! after_stop || fail "a failed lock was not reported"
[ ! -e "$marker" ] || fail "the marker was set without a lock"

# While Guardian is off, a stop does not lock.
$ctl off
for _ in $(seq 80); do [ ! -e "$marker" ] || break; sleep 0.1; done
[ -e "$marker" ] || fail "no marker while turned off"
