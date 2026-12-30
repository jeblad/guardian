/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "daemon/settings.h"

#include "daemon/files.h"
#include "daemon/pin.h"

#define GROUP "guardian"

void guardian_settings_defaults(struct guardian_settings *settings)
{
    *settings = (struct guardian_settings){
        .memory_keys = true,
        .security_keys = true,
        .hard_lock_seconds = GUARDIAN_HARD_LOCK_DEFAULT,
        .password_length = guardian_password_length()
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

bool guardian_settings_set_password_length(struct guardian_settings *settings,
                                           uint32_t length)
{
    if (length != 0 && (length < GUARDIAN_PASSWORD_LENGTH_MIN
                        || length > GUARDIAN_PASSWORD_LENGTH_MAX)) {
        return false;
    }
    settings->password_length = length;
    return true;
}

static bool load_password_length(GKeyFile *file,
                                 struct guardian_settings *settings)
{
    GError *error = NULL;

    if (!g_key_file_has_key(file, GROUP, "password-length", NULL)) {
        return true;
    }
    const guint64 length =
        g_key_file_get_uint64(file, GROUP, "password-length", &error);
    if (error != NULL) {
        g_error_free(error);
        return false;
    }
    return length <= UINT32_MAX
        && guardian_settings_set_password_length(settings, (uint32_t)length);
}

/* A missing value keeps the default, so that new settings can be added. */
static bool load_boolean(GKeyFile *file, const char *name, bool *value)
{
    GError *error = NULL;

    if (!g_key_file_has_key(file, GROUP, name, NULL)) {
        return true;
    }
    const gboolean loaded = g_key_file_get_boolean(file, GROUP, name, &error);
    if (error != NULL) {
        g_error_free(error);
        return false;
    }
    *value = loaded;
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
    bool ok = load_boolean(file, "memory-keys", &settings->memory_keys)
        && load_boolean(file, "security-keys", &settings->security_keys)
        && load_boolean(file, "pin-bits", &settings->pin_bits)
        && load_password_length(file, settings);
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
    g_key_file_set_boolean(file, GROUP, "security-keys",
                           settings->security_keys);
    g_key_file_set_uint64(file, GROUP, "hard-lock-seconds",
                          settings->hard_lock_seconds);
    g_key_file_set_boolean(file, GROUP, "pin-bits", settings->pin_bits);
    g_key_file_set_uint64(file, GROUP, "password-length",
                          settings->password_length);
    const bool ok = guardian_save_private(path, file);
    g_key_file_free(file);
    return ok;
}
