/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_CORE_KEY_WATCH_H
#define GUARDIAN_CORE_KEY_WATCH_H

#include <stdbool.h>
#include <stdint.h>

/* Decides when the absence of the key should lock the session. It has no clock
 * and does no input or output, so that every path can be tested.
 *
 * The watch is armed when the key is first seen, and again when the key is seen
 * after a lock. A user who unlocks with a password and has no key is therefore
 * not locked out again at once. */
struct guardian_key_watch {
    uint64_t grace_ms;
    uint64_t absent_since_ms;
    bool armed;
    bool present;
};

void guardian_key_watch_init(struct guardian_key_watch *watch,
                             uint64_t grace_ms);

/* Reports whether the verified key is present now. Returns true exactly once
 * per absence, when the session must be locked. */
bool guardian_key_watch_update(struct guardian_key_watch *watch, bool present,
                               uint64_t now_ms);

#endif
