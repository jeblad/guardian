/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "core/state.h"

bool guardian_state_is_unlocked(enum guardian_state state)
{
    switch (state) {
    case GUARDIAN_ACTIVE_FACE:
    case GUARDIAN_KEY_HOLD:
    case GUARDIAN_PRESENCE_LOST:
    case GUARDIAN_REVERIFY_FACE:
    case GUARDIAN_LIVENESS_PHASE_1:
    case GUARDIAN_LIVENESS_PHASE_2:
    case GUARDIAN_PRIVACY_DIMMED:
    case GUARDIAN_SHARING_MODE:
    case GUARDIAN_ACTIVE_NO_CAMERA:
    case GUARDIAN_NO_CAMERA_KEY_OUT:
    case GUARDIAN_NO_CAMERA_NOTICE:
        return true;
    case GUARDIAN_LOCKED:
    case GUARDIAN_SUSPENDED:
        return false;
    }
    return false;
}
