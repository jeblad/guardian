/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "daemon/settings.h"

#include "daemon/files.h"
#include "daemon/pin.h"

#include <string.h>

#define GROUP "guardian"

static const char *const pace_names[GUARDIAN_PACES] = GUARDIAN_PACE_NAMES;

uint32_t guardian_wait_seconds(const struct guardian_wait *wait)
{
    switch (wait->pace) {
    case GUARDIAN_FAST: return wait->normal > 1 ? wait->normal / 2 : 1;
    case GUARDIAN_SLOW: return wait->normal * 2;
    case GUARDIAN_NORMAL:
    case GUARDIAN_PACES:
    default: return wait->normal;
    }
}

const char *guardian_pace_name(enum guardian_pace pace)
{
    return pace_names[pace < GUARDIAN_PACES ? pace : GUARDIAN_NORMAL];
}

bool guardian_wait_set_pace(struct guardian_wait *wait, const char *name)
{
    for (int i = 0; i < GUARDIAN_PACES; i++) {
        if (strcmp(name, pace_names[i]) == 0) {
            wait->pace = (enum guardian_pace)i;
            return true;
        }
    }
    return false;
}

void guardian_settings_defaults(struct guardian_settings *settings)
{
    *settings = (struct guardian_settings){
        .switches = {.enabled = true, .camera = true},
        .hard_lock = {GUARDIAN_NORMAL, GUARDIAN_HARD_LOCK_DEFAULT},
        .answer = {GUARDIAN_NORMAL, GUARDIAN_ANSWER_DEFAULT},
        .password_length = guardian_password_length()
    };
}

bool guardian_settings_set_hard_lock_normal(struct guardian_settings *settings,
                                            uint32_t seconds)
{
    if (seconds < GUARDIAN_HARD_LOCK_MIN || seconds > GUARDIAN_HARD_LOCK_MAX) {
        return false;
    }
    settings->hard_lock.normal = seconds;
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

bool guardian_settings_set_answer_normal(struct guardian_settings *settings,
                                         uint32_t seconds)
{
    if (seconds < GUARDIAN_ANSWER_MIN || seconds > GUARDIAN_ANSWER_MAX) {
        return false;
    }
    settings->answer.normal = seconds;
    return true;
}

/* Loads a number through the function that checks it. Like the other values, a
 * missing one keeps the default. */
static bool load_number(GKeyFile *file, const char *name,
                        struct guardian_settings *settings,
                        bool (*set)(struct guardian_settings *, uint32_t))
{
    GError *error = NULL;

    if (!g_key_file_has_key(file, GROUP, name, NULL)) {
        return true;
    }
    const guint64 number = g_key_file_get_uint64(file, GROUP, name, &error);
    if (error != NULL) {
        g_error_free(error);
        return false;
    }
    return number <= UINT32_MAX && set(settings, (uint32_t)number);
}

static bool load_pace(GKeyFile *file, const char *name,
                      struct guardian_wait *wait)
{
    char *pace = g_key_file_get_string(file, GROUP, name, NULL);
    const bool ok = pace != NULL ? guardian_wait_set_pace(wait, pace)
                                 : !g_key_file_has_key(file, GROUP, name, NULL);

    g_free(pace);
    return ok;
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

    guardian_settings_defaults(settings);
    GKeyFile *file = guardian_load_private(path, &missing);
    if (file == NULL) {
        return missing;
    }
    const bool ok = g_key_file_has_group(file, GROUP)
        && load_boolean(file, "enabled", &settings->switches.enabled)
        && load_boolean(file, "camera", &settings->switches.camera)
        && load_boolean(file, "pin-bits", &settings->pin_bits)
        && load_number(file, "password-length", settings,
                       guardian_settings_set_password_length)
        && load_pace(file, "hard-lock", &settings->hard_lock)
        && load_pace(file, "answer-time", &settings->answer)
        && load_number(file, "hard-lock-normal", settings,
                       guardian_settings_set_hard_lock_normal)
        && load_number(file, "answer-normal", settings,
                       guardian_settings_set_answer_normal);
    g_key_file_free(file);
    return ok;
}

bool guardian_settings_save(const char *path,
                            const struct guardian_settings *settings)
{
    GKeyFile *file = g_key_file_new();

    g_key_file_set_string(file, GROUP, "hard-lock",
                          guardian_pace_name(settings->hard_lock.pace));
    g_key_file_set_uint64(file, GROUP, "hard-lock-normal",
                          settings->hard_lock.normal);
    g_key_file_set_string(file, GROUP, "answer-time",
                          guardian_pace_name(settings->answer.pace));
    g_key_file_set_uint64(file, GROUP, "answer-normal",
                          settings->answer.normal);
    g_key_file_set_boolean(file, GROUP, "enabled", settings->switches.enabled);
    g_key_file_set_boolean(file, GROUP, "camera", settings->switches.camera);
    g_key_file_set_boolean(file, GROUP, "pin-bits", settings->pin_bits);
    g_key_file_set_uint64(file, GROUP, "password-length",
                          settings->password_length);
    const bool ok = guardian_save_private(path, file);
    g_key_file_free(file);
    return ok;
}
