/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_DAEMON_SETTINGS_H
#define GUARDIAN_DAEMON_SETTINGS_H

#include <stdbool.h>
#include <stdint.h>

#define GUARDIAN_GRACE_DEFAULT 7U
#define GUARDIAN_GRACE_MIN 1U
#define GUARDIAN_GRACE_MAX 60U
#define GUARDIAN_KEY_FILE_SIZE 1024U

struct guardian_settings {
    bool enabled;
    uint32_t grace_seconds;
    char key_file[GUARDIAN_KEY_FILE_SIZE]; /* Empty if not configured. */
};

void guardian_settings_defaults(struct guardian_settings *settings);

/* All values come from outside the service, and are checked here. */
bool guardian_settings_set_grace(struct guardian_settings *settings,
                                 uint32_t seconds);
bool guardian_settings_set_key_file(struct guardian_settings *settings,
                                    const char *path);

/* A missing file gives the defaults. Fails if the file is damaged, has invalid
 * values, or can be accessed by others. */
bool guardian_settings_load(const char *path,
                            struct guardian_settings *settings);
bool guardian_settings_save(const char *path,
                            const struct guardian_settings *settings);

#endif
