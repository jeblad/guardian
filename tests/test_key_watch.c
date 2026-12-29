/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "check.h"
#include "core/key_watch.h"

int main(void)
{
    struct guardian_key_watch watch;

    /* Without ever having seen the key, it never locks. */
    guardian_key_watch_init(&watch, 5000);
    CHECK(!guardian_key_watch_update(&watch, false, 0));
    CHECK(!guardian_key_watch_update(&watch, false, 100000));

    /* The key returns within the grace period. */
    CHECK(!guardian_key_watch_update(&watch, true, 100000));
    CHECK(!guardian_key_watch_update(&watch, false, 101000));
    CHECK(!guardian_key_watch_update(&watch, false, 105999));
    CHECK(!guardian_key_watch_update(&watch, true, 106000));

    /* The next absence gets a full grace period, and locks once. */
    CHECK(!guardian_key_watch_update(&watch, false, 107000));
    CHECK(!guardian_key_watch_update(&watch, false, 111999));
    CHECK(guardian_key_watch_update(&watch, false, 112000));
    CHECK(!guardian_key_watch_update(&watch, false, 200000));

    /* It is armed again when the key returns. */
    CHECK(!guardian_key_watch_update(&watch, true, 300000));
    CHECK(!guardian_key_watch_update(&watch, false, 300500));
    CHECK(guardian_key_watch_update(&watch, false, 305500));

    /* A clock that runs backwards locks at once. */
    CHECK(!guardian_key_watch_update(&watch, true, 400000));
    CHECK(!guardian_key_watch_update(&watch, false, 400500));
    CHECK(guardian_key_watch_update(&watch, false, 400));

    /* No grace period. */
    guardian_key_watch_init(&watch, 0);
    CHECK(!guardian_key_watch_update(&watch, true, 1000));
    CHECK(guardian_key_watch_update(&watch, false, 1000));
    return EXIT_SUCCESS;
}
