/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_DAEMON_SETTINGS_H
#define GUARDIAN_DAEMON_SETTINGS_H

#include "core/switch.h"

#include <stdbool.h>
#include <stdint.h>

/* The normal times. The settings application also offers a fast one, which is half
 * as long, and a slow one, which is twice as long. Others can be set from the
 * command line. */
#define GUARDIAN_HARD_LOCK_DEFAULT 14U
#define GUARDIAN_HARD_LOCK_MIN 1U
#define GUARDIAN_HARD_LOCK_MAX 60U
#define GUARDIAN_ANSWER_DEFAULT 30U
#define GUARDIAN_ANSWER_MIN 5U
#define GUARDIAN_ANSWER_MAX 120U

struct guardian_settings {
    /* The camera is only used for the picture in the settings so far. */
    struct guardian_switches switches;
    /* The time before hard locking, which happens almost at once when there is
     * good reason to believe that the user has left. */
    uint32_t hard_lock_seconds;
    /* Soft locking: the time to respond. When to ask follows from this and from
     * when the desktop dims the screen. */
    uint32_t answer_seconds;
    /* How to recognize the PIN of keys that are registered from now on: by check
     * bits, or by being shorter than a password. */
    bool pin_bits;
    /* The minimum length of a password, or 0 if it is not known. */
    uint32_t password_length;
};

void guardian_settings_defaults(struct guardian_settings *settings);

/* The value comes from outside the service, and is checked here. */
bool guardian_settings_set_hard_lock_seconds(struct guardian_settings *settings,
                                             uint32_t seconds);

bool guardian_settings_set_answer_seconds(struct guardian_settings *settings,
                                          uint32_t seconds);
bool guardian_settings_set_password_length(struct guardian_settings *settings,
                                           uint32_t length);

/* A missing file gives the defaults. Fails if the file is damaged, has invalid
 * values, or can be accessed by others. */
bool guardian_settings_load(const char *path,
                            struct guardian_settings *settings);
bool guardian_settings_save(const char *path,
                            const struct guardian_settings *settings);

#endif
