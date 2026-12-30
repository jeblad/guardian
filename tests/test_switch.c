/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "check.h"
#include "core/switch.h"

int main(void)
{
    struct guardian_switch change = {0};

    /* Nothing has been changed. */
    CHECK(!guardian_switch_must_lock(&change, 1000));
    CHECK(!guardian_switch_must_turn_off(&change, false));

    /* Off: a pause, one lock, and no effect before the screen is unlocked. */
    CHECK(guardian_switch_start(&change, true, 1000));
    CHECK(!guardian_switch_start(&change, false, 1500));
    CHECK(!guardian_switch_must_lock(&change, 2999));
    CHECK(!guardian_switch_must_turn_off(&change, false));
    CHECK(guardian_switch_must_lock(&change, 3000));
    CHECK(!guardian_switch_must_lock(&change, 3001));
    CHECK(!guardian_switch_must_turn_off(&change, false));
    guardian_switch_lock_done(&change, true);
    CHECK(!guardian_switch_must_turn_off(&change, true));
    CHECK(guardian_switch_must_turn_off(&change, false));
    CHECK(!guardian_switch_must_turn_off(&change, false));

    /* The screen could not be locked, so Guardian stays on. */
    CHECK(guardian_switch_start(&change, true, 5000));
    CHECK(guardian_switch_must_lock(&change, 7000));
    guardian_switch_lock_done(&change, false);
    CHECK(!guardian_switch_must_turn_off(&change, false));

    /* On: the same, but there is nothing to turn off. */
    CHECK(guardian_switch_start(&change, false, 9000));
    CHECK(guardian_switch_must_lock(&change, 11000));
    guardian_switch_lock_done(&change, true);
    CHECK(!guardian_switch_must_turn_off(&change, false));

    /* The clock runs backwards. */
    CHECK(guardian_switch_start(&change, true, 20000));
    CHECK(guardian_switch_must_lock(&change, 19999));
    return EXIT_SUCCESS;
}
