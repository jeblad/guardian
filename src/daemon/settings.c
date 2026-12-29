/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "daemon/settings.h"

#include "daemon/files.h"

#define GROUP "guardian"

void guardian_settings_defaults(struct guardian_settings *settings)
{
    *settings = (struct guardian_settings){
        .memory_keys = true, .hard_lock_seconds = GUARDIAN_HARD_LOCK_DEFAULT
    };
}

bool guardian_settings_set_hard_lock_seconds(struct guardian_settings *settings,
                                             uint32_t seconds)
{
    if (seconds < GUARDIAN_HARD_LOCK_MIN || seconds > GUARDIAN_HARD_LOCK_MAX) {
        return false;
    }
    settings->hard_lock_seconds = seconds;
    return true;
}

bool guardian_settings_load(const char *path,
                            struct guardian_settings *settings)
{
    gboolean missing = FALSE;
    GError *error = NULL;

    guardian_settings_defaults(settings);
    GKeyFile *file = guardian_load_private(path, &missing);
    if (file == NULL) {
        return missing;
    }
    settings->memory_keys =
        g_key_file_get_boolean(file, GROUP, "memory-keys", &error);
    bool ok = error == NULL;
    g_clear_error(&error);
    const guint64 seconds =
        g_key_file_get_uint64(file, GROUP, "hard-lock-seconds", &error);
    ok = ok && error == NULL && seconds <= UINT32_MAX
        && guardian_settings_set_hard_lock_seconds(settings, (uint32_t)seconds);
    g_clear_error(&error);
    g_key_file_free(file);
    return ok;
}

bool guardian_settings_save(const char *path,
                            const struct guardian_settings *settings)
{
    GKeyFile *file = g_key_file_new();

    g_key_file_set_boolean(file, GROUP, "memory-keys", settings->memory_keys);
    g_key_file_set_uint64(file, GROUP, "hard-lock-seconds",
                          settings->hard_lock_seconds);
    const bool ok = guardian_save_private(path, file);
    g_key_file_free(file);
    return ok;
}
