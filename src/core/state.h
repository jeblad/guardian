/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_CORE_STATE_H
#define GUARDIAN_CORE_STATE_H

#include <stdbool.h>

/* The states of the state machine in the specification, section 7.
 *
 * GUARDIAN_LOCKED is zero on purpose: zeroed memory means locked. */
enum guardian_state {
    GUARDIAN_LOCKED = 0,
    GUARDIAN_SUSPENDED,
    GUARDIAN_ACTIVE_FACE,
    GUARDIAN_KEY_HOLD,
    GUARDIAN_PRESENCE_LOST,
    GUARDIAN_REVERIFY_FACE,
    GUARDIAN_LIVENESS_PHASE_1,
    GUARDIAN_LIVENESS_PHASE_2,
    GUARDIAN_PRIVACY_DIMMED,
    GUARDIAN_SHARING_MODE,
    GUARDIAN_ACTIVE_NO_CAMERA,
    GUARDIAN_NO_CAMERA_KEY_OUT,
    GUARDIAN_NO_CAMERA_NOTICE
};

/* Returns true only for a known state in which the session is unlocked. Any
 * other value, including an invalid one, counts as locked (fail-closed). */
bool guardian_state_is_unlocked(enum guardian_state state);

#endif
