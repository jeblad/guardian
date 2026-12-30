/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_DAEMON_SETTINGS_H
#define GUARDIAN_DAEMON_SETTINGS_H

#include <stdbool.h>
#include <stdint.h>

#define GUARDIAN_HARD_LOCK_DEFAULT 7U
#define GUARDIAN_HARD_LOCK_MIN 1U
#define GUARDIAN_HARD_LOCK_MAX 60U
#define GUARDIAN_ASK_DEFAULT 5U
#define GUARDIAN_ASK_MIN 1U
#define GUARDIAN_ASK_MAX 60U
#define GUARDIAN_ANSWER_DEFAULT 45U
#define GUARDIAN_ANSWER_MIN 5U
#define GUARDIAN_ANSWER_MAX 120U

struct guardian_settings {
    /* Whether Guardian is turned on. */
    bool enabled;
    /* Whether the camera may be used. Nothing uses it yet. */
    bool camera;
    /* The time before hard locking, which happens almost at once when there is
     * good reason to believe that the user has left. */
    uint32_t hard_lock_seconds;
    /* Soft locking: the time without a sign of life before the user is asked for
     * a response, and the time to respond. The first is not in use yet. */
    uint32_t ask_minutes;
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

bool guardian_settings_set_ask_minutes(struct guardian_settings *settings,
                                       uint32_t minutes);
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
