/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "core/key_watch.h"

void guardian_key_watch_init(struct guardian_key_watch *watch,
                             uint64_t grace_ms)
{
    *watch = (struct guardian_key_watch){.grace_ms = grace_ms};
}

bool guardian_key_watch_update(struct guardian_key_watch *watch, bool present,
                               uint64_t now_ms)
{
    const bool was_present = watch->present;

    watch->present = present;
    if (present) {
        watch->armed = true;
        return false;
    }
    if (!watch->armed) {
        return false;
    }
    if (was_present) {
        watch->absent_since_ms = now_ms;
    }
    /* A clock that runs backwards must not extend the grace period. */
    if (now_ms < watch->absent_since_ms
        || now_ms - watch->absent_since_ms >= watch->grace_ms) {
        watch->armed = false;
        return true;
    }
    return false;
}
