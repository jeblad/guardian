/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_DAEMON_SETTINGS_H
#define GUARDIAN_DAEMON_SETTINGS_H

#include "bus/names.h"
#include "core/switch.h"

#include <stdbool.h>
#include <stdint.h>

/* The normal times, in seconds. The limits leave room for the slow and the fast
 * ones. They are only defined here, and not told to the user. */
#define GUARDIAN_HARD_LOCK_DEFAULT 14U
#define GUARDIAN_HARD_LOCK_MIN 1U
#define GUARDIAN_HARD_LOCK_MAX 30U
#define GUARDIAN_ANSWER_DEFAULT 30U
#define GUARDIAN_ANSWER_MIN 10U
#define GUARDIAN_ANSWER_MAX 60U

/* What the user has chosen, and how long the normal time is. */
struct guardian_wait {
    enum guardian_pace pace;
    uint32_t normal;
};

struct guardian_settings {
    /* The camera is only used for the picture in the settings so far. */
    struct guardian_switches switches;
    /* The time before hard locking, which happens almost at once when there is
     * good reason to believe that the user has left. */
    struct guardian_wait hard_lock;
    /* Soft locking: the time to respond. When to ask follows from this and from
     * when the desktop dims the screen. */
    struct guardian_wait answer;
    /* How to recognize the PIN of keys that are registered from now on: by check
     * bits, or by being shorter than a password. */
    bool pin_bits;
    /* The minimum length of a password, or 0 if it is not known. */
    uint32_t password_length;
};

void guardian_settings_defaults(struct guardian_settings *settings);

/* How long to wait. At least a second. */
uint32_t guardian_wait_seconds(const struct guardian_wait *wait);
/* The name of a pace, such as "fast". The opposite fails for unknown names. */
const char *guardian_pace_name(enum guardian_pace pace);
bool guardian_wait_set_pace(struct guardian_wait *wait, const char *name);

/* The values come from outside the service, and are checked here. */
bool guardian_settings_set_hard_lock_normal(struct guardian_settings *settings,
                                            uint32_t seconds);
bool guardian_settings_set_answer_normal(struct guardian_settings *settings,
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
