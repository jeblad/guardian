/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "daemon/settings.h"

#include <errno.h>
#include <fcntl.h>
#include <glib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define GROUP "guardian"
#define MAX_FILE_SIZE 4096

void guardian_settings_defaults(struct guardian_settings *settings)
{
    *settings = (struct guardian_settings){
        .enabled = true, .grace_seconds = GUARDIAN_GRACE_DEFAULT
    };
}

bool guardian_settings_set_grace(struct guardian_settings *settings,
                                 uint32_t seconds)
{
    if (seconds < GUARDIAN_GRACE_MIN || seconds > GUARDIAN_GRACE_MAX) {
        return false;
    }
    settings->grace_seconds = seconds;
    return true;
}

/* An absolute path without "." or ".." parts or control characters. */
static bool valid_path(const char *path)
{
    if (path[0] != '/' || strlen(path) >= GUARDIAN_KEY_FILE_SIZE
        || !g_utf8_validate(path, -1, NULL)) {
        return false;
    }
    for (const char *c = path; *c != '\0'; c++) {
        if (g_ascii_iscntrl(*c)) {
            return false;
        }
        if (c[0] == '/' && c[1] == '.'
            && (c[2] == '/' || c[2] == '\0'
                || (c[2] == '.' && (c[3] == '/' || c[3] == '\0')))) {
            return false;
        }
    }
    return true;
}

bool guardian_settings_set_key_file(struct guardian_settings *settings,
                                    const char *path)
{
    if (path[0] != '\0' && !valid_path(path)) {
        return false;
    }
    g_strlcpy(settings->key_file, path, sizeof settings->key_file);
    return true;
}

static bool parse(const char *text, size_t size,
                  struct guardian_settings *settings)
{
    GKeyFile *file = g_key_file_new();
    GError *error = NULL;
    bool ok = g_key_file_load_from_data(file, text, size, G_KEY_FILE_NONE, NULL);

    if (ok) {
        const gboolean enabled =
            g_key_file_get_boolean(file, GROUP, "enabled", &error);
        ok = error == NULL;
        g_clear_error(&error);
        const guint64 grace =
            g_key_file_get_uint64(file, GROUP, "grace-seconds", &error);
        ok = ok && error == NULL && grace <= UINT32_MAX
            && guardian_settings_set_grace(settings, (uint32_t)grace);
        g_clear_error(&error);
        char *key_file = g_key_file_get_string(file, GROUP, "key-file", NULL);
        ok = ok && key_file != NULL
            && guardian_settings_set_key_file(settings, key_file);
        g_free(key_file);
        settings->enabled = enabled;
    }
    g_key_file_free(file);
    return ok;
}

bool guardian_settings_load(const char *path,
                            struct guardian_settings *settings)
{
    char text[MAX_FILE_SIZE];
    struct stat info;
    bool ok = false;

    guardian_settings_defaults(settings);
    const int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) {
        return errno == ENOENT;
    }
    if (fstat(fd, &info) == 0 && S_ISREG(info.st_mode)
        && info.st_uid == geteuid() && (info.st_mode & 077) == 0
        && info.st_size > 0 && info.st_size <= MAX_FILE_SIZE) {
        const ssize_t size = read(fd, text, sizeof text);
        ok = size == info.st_size && parse(text, (size_t)size, settings);
    }
    close(fd);
    return ok;
}

bool guardian_settings_save(const char *path,
                            const struct guardian_settings *settings)
{
    GKeyFile *file = g_key_file_new();
    gsize size = 0;

    g_key_file_set_boolean(file, GROUP, "enabled", settings->enabled);
    g_key_file_set_uint64(file, GROUP, "grace-seconds",
                          settings->grace_seconds);
    g_key_file_set_string(file, GROUP, "key-file", settings->key_file);
    char *text = g_key_file_to_data(file, &size, NULL);
    const bool ok = g_file_set_contents_full(
        path, text, (gssize)size,
        G_FILE_SET_CONTENTS_CONSISTENT | G_FILE_SET_CONTENTS_DURABLE, 0600,
        NULL);
    g_free(text);
    g_key_file_free(file);
    return ok;
}
