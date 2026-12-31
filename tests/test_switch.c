/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "check.h"
#include "core/switch.h"

int main(void)
{
    const struct guardian_switches on = {.enabled = true, .camera = true};
    const struct guardian_switches off = {.enabled = false, .camera = true};
    const struct guardian_switches both_off = {0};
    struct guardian_switch change = {0};

    /* Nothing has been changed. */
    CHECK(!guardian_switch_must_lock(&change, 1000));
    CHECK(!guardian_switch_must_apply(&change, false));

    /* A pause, one lock, and no effect before the screen is unlocked. */
    guardian_switch_request(&change, off, 1000);
    CHECK(!guardian_switch_must_lock(&change, 2999));
    CHECK(!guardian_switch_must_apply(&change, false));
    CHECK(guardian_switch_must_lock(&change, 3000));
    CHECK(!guardian_switch_must_lock(&change, 3001));
    CHECK(!guardian_switch_must_apply(&change, false));
    guardian_switch_lock_done(&change, true);
    CHECK(!guardian_switch_must_apply(&change, true));
    CHECK(guardian_switch_must_apply(&change, false));
    CHECK(!change.wanted.enabled && change.wanted.camera);
    CHECK(!guardian_switch_must_apply(&change, false));

    /* Two changes share one lock. The second starts the pause again. */
    guardian_switch_request(&change, off, 5000);
    guardian_switch_request(&change, both_off, 6500);
    CHECK(!guardian_switch_must_lock(&change, 8499));
    CHECK(guardian_switch_must_lock(&change, 8500));
    guardian_switch_lock_done(&change, true);
    CHECK(guardian_switch_must_apply(&change, false));
    CHECK(!change.wanted.enabled && !change.wanted.camera);

    /* A change that is taken back still locks. */
    guardian_switch_request(&change, off, 10000);
    guardian_switch_request(&change, on, 10500);
    CHECK(guardian_switch_must_lock(&change, 12500));
    /* A change after the pause does not lock once more. */
    guardian_switch_request(&change, both_off, 12600);
    CHECK(!guardian_switch_must_lock(&change, 20000));
    guardian_switch_lock_done(&change, true);
    CHECK(guardian_switch_must_apply(&change, false));

    /* The screen could not be locked, so nothing changes. */
    guardian_switch_request(&change, off, 30000);
    CHECK(guardian_switch_must_lock(&change, 32000));
    guardian_switch_lock_done(&change, false);
    CHECK(!guardian_switch_must_apply(&change, false));

    /* The clock runs backwards. */
    guardian_switch_request(&change, off, 40000);
    CHECK(guardian_switch_must_lock(&change, 39999));
    return EXIT_SUCCESS;
}
