/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "check.h"
#include "core/state.h"

int main(void)
{
    /* Zeroed memory means locked. */
    static enum guardian_state zeroed;
    CHECK(!guardian_state_is_unlocked(zeroed));

    CHECK(!guardian_state_is_unlocked(GUARDIAN_LOCKED));
    CHECK(!guardian_state_is_unlocked(GUARDIAN_SUSPENDED));
    CHECK(guardian_state_is_unlocked(GUARDIAN_ACTIVE_FACE));
    CHECK(guardian_state_is_unlocked(GUARDIAN_NO_CAMERA_NOTICE));

    /* A value just outside the known states fails closed. */
    CHECK(!guardian_state_is_unlocked(
        (enum guardian_state)(GUARDIAN_NO_CAMERA_NOTICE + 1)));
    return EXIT_SUCCESS;
}
