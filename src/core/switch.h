/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_CORE_SWITCH_H
#define GUARDIAN_CORE_SWITCH_H

#include <stdbool.h>
#include <stdint.h>

/* Turning Guardian on or off. After a short pause the screen is locked, so that
 * the user has to authenticate. Turning it off takes effect only when the screen
 * has been locked and unlocked again, so whoever finds an open session cannot
 * turn it off without the password. Like the key watch, this has no clock of its
 * own. */
enum guardian_switch_stage {
    GUARDIAN_SWITCH_IDLE = 0,
    GUARDIAN_SWITCH_PAUSING,
    GUARDIAN_SWITCH_LOCKING,
    GUARDIAN_SWITCH_LOCKED
};

struct guardian_switch {
    enum guardian_switch_stage stage;
    bool turning_off;
    uint64_t started_ms;
};

/* Returns false if a change is already in progress. */
bool guardian_switch_start(struct guardian_switch *change, bool turning_off,
                           uint64_t now_ms);

/* Returns true exactly once, when the screen must be locked. */
bool guardian_switch_must_lock(struct guardian_switch *change, uint64_t now_ms);

/* The attempt to lock is over. If it failed, the change is cancelled. */
void guardian_switch_lock_done(struct guardian_switch *change, bool locked);

/* Reports whether the screen is locked now. Returns true exactly once, when the
 * user has unlocked it and Guardian must be turned off. */
bool guardian_switch_must_turn_off(struct guardian_switch *change, bool locked);

#endif
