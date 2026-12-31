/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "core/switch.h"

/* Long enough to see what was changed, and to change something more. */
#define PAUSE_MS 2000U

void guardian_switch_request(struct guardian_switch *change,
                             struct guardian_switches wanted, uint64_t now_ms)
{
    if (change->stage == GUARDIAN_SWITCH_IDLE) {
        change->stage = GUARDIAN_SWITCH_PAUSING;
    }
    change->wanted = wanted;
    change->changed_ms = now_ms;
}

bool guardian_switch_must_lock(struct guardian_switch *change, uint64_t now_ms)
{
    /* A clock that runs backwards must not extend the pause. */
    if (change->stage != GUARDIAN_SWITCH_PAUSING
        || (now_ms >= change->changed_ms
            && now_ms - change->changed_ms < PAUSE_MS)) {
        return false;
    }
    change->stage = GUARDIAN_SWITCH_LOCKING;
    return true;
}

void guardian_switch_lock_done(struct guardian_switch *change, bool locked)
{
    if (change->stage == GUARDIAN_SWITCH_LOCKING) {
        change->stage =
            locked ? GUARDIAN_SWITCH_LOCKED : GUARDIAN_SWITCH_IDLE;
    }
}

bool guardian_switch_must_apply(struct guardian_switch *change, bool locked)
{
    if (change->stage != GUARDIAN_SWITCH_LOCKED || locked) {
        return false;
    }
    change->stage = GUARDIAN_SWITCH_IDLE;
    return true;
}
