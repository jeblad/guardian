/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "core/switch.h"

/* Long enough to see what was changed. */
#define PAUSE_MS 2000U

bool guardian_switch_start(struct guardian_switch *change, bool turning_off,
                           uint64_t now_ms)
{
    if (change->stage != GUARDIAN_SWITCH_IDLE) {
        return false;
    }
    *change = (struct guardian_switch){
        .stage = GUARDIAN_SWITCH_PAUSING,
        .turning_off = turning_off,
        .started_ms = now_ms
    };
    return true;
}

bool guardian_switch_must_lock(struct guardian_switch *change, uint64_t now_ms)
{
    /* A clock that runs backwards must not extend the pause. */
    if (change->stage != GUARDIAN_SWITCH_PAUSING
        || (now_ms >= change->started_ms
            && now_ms - change->started_ms < PAUSE_MS)) {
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

bool guardian_switch_must_turn_off(struct guardian_switch *change, bool locked)
{
    if (change->stage != GUARDIAN_SWITCH_LOCKED || locked) {
        return false;
    }
    change->stage = GUARDIAN_SWITCH_IDLE;
    return change->turning_off;
}
