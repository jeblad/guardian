/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "app/help_file.h"

#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_SIZE (512 * 1024)

static bool read_all(int fd, char *buffer, size_t size)
{
    size_t done = 0;

    while (done < size) {
        const ssize_t count = read(fd, buffer + done, size - done);
        if (count == 0 || (count < 0 && errno != EINTR)) {
            return false;
        }
        done += count > 0 ? (size_t)count : 0;
    }
    return true;
}

/* The checksum is of what has been read, so it does not matter who can write to
 * the file, or if it is changed afterwards. */
char *guardian_help_read(const char *directory,
                         const struct guardian_help_checksum *checksum)
{
    char *path = g_build_filename(directory, checksum->file, NULL);
    /* Not blocking, in case it is not a regular file. */
    const int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    struct stat status;
    char *text = NULL;

    g_free(path);
    if (fd < 0) {
        return NULL;
    }
    if (fstat(fd, &status) == 0 && S_ISREG(status.st_mode) && status.st_size > 0
        && status.st_size <= MAX_SIZE) {
        const size_t size = (size_t)status.st_size;
        text = g_malloc0(size + 1);
        char *actual = read_all(fd, text, size)
            ? g_compute_checksum_for_data(G_CHECKSUM_SHA256,
                                          (const guchar *)text, size)
            : NULL;
        if (g_strcmp0(actual, checksum->sha256) != 0) {
            g_clear_pointer(&text, g_free);
        }
        g_free(actual);
    }
    close(fd);
    return text;
}

static char *load_language(const char *language, const char *page)
{
    char *file = g_strdup_printf("%s/%s.help", language, page);
    char *program = g_file_read_link("/proc/self/exe", NULL);
    char *beside = program != NULL ? g_path_get_dirname(program) : g_strdup(".");
    /* Where the build places it, for running without installing. */
    char *built = g_build_filename(beside, "help", NULL);
    char *text = NULL;

    for (const struct guardian_help_checksum *entry = guardian_help_checksums;
         entry->file != NULL && text == NULL; entry++) {
        if (g_str_equal(entry->file, file)) {
            text = guardian_help_read(GUARDIAN_HELP_DIR, entry);
            if (text == NULL) {
                text = guardian_help_read(built, entry);
            }
        }
    }
    g_free(built);
    g_free(beside);
    g_free(program);
    g_free(file);
    return text;
}

char *guardian_help_load(const char *page)
{
    char *text = NULL;

    for (const char *const *language = g_get_language_names();
         *language != NULL && text == NULL; language++) {
        text = load_language(*language, page);
    }
    return text != NULL ? text : load_language("en", page);
}
