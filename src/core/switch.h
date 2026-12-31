/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_CORE_SWITCH_H
#define GUARDIAN_CORE_SWITCH_H

#include <stdbool.h>
#include <stdint.h>

/* What the user can turn on and off. */
struct guardian_switches {
    bool enabled; /* Guardian itself. */
    bool camera;
};

enum guardian_switch_stage {
    GUARDIAN_SWITCH_IDLE = 0,
    GUARDIAN_SWITCH_PAUSING,
    GUARDIAN_SWITCH_LOCKING,
    GUARDIAN_SWITCH_LOCKED
};

/* Every change locks the screen after a short pause, and takes effect when the
 * user has unlocked it. All changes until then share the same lock, so their
 * order does not matter. Whoever finds an open session can change nothing
 * without the password. Like the key watch, this has no clock of its own. */
struct guardian_switch {
    enum guardian_switch_stage stage;
    uint64_t changed_ms;
    struct guardian_switches wanted; /* Only valid if not idle. */
};

/* Asks for a change. Each change starts the pause again. */
void guardian_switch_request(struct guardian_switch *change,
                             struct guardian_switches wanted, uint64_t now_ms);

/* Returns true exactly once, when the screen must be locked. */
bool guardian_switch_must_lock(struct guardian_switch *change, uint64_t now_ms);

/* The attempt to lock is over. If it failed, all changes are discarded. */
void guardian_switch_lock_done(struct guardian_switch *change, bool locked);

/* Reports whether the screen is locked now. Returns true exactly once, when the
 * user has unlocked it and the wanted values take effect. */
bool guardian_switch_must_apply(struct guardian_switch *change, bool locked);

#endif
