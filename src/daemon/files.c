/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "daemon/files.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_FILE_SIZE 4096

GKeyFile *guardian_load_private(const char *path, gboolean *missing)
{
    char text[MAX_FILE_SIZE];
    struct stat info;
    GKeyFile *file = NULL;
    /* O_NONBLOCK: do not hang if the path turns out to be a FIFO. */
    const int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);

    *missing = fd < 0 && errno == ENOENT;
    if (fd < 0) {
        return NULL;
    }
    if (fstat(fd, &info) == 0 && S_ISREG(info.st_mode)
        && info.st_uid == geteuid() && (info.st_mode & 077) == 0
        && info.st_size > 0 && info.st_size <= MAX_FILE_SIZE) {
        const ssize_t size = read(fd, text, sizeof text);
        file = g_key_file_new();
        if (size != info.st_size
            || !g_key_file_load_from_data(file, text, (gsize)size,
                                          G_KEY_FILE_NONE, NULL)) {
            g_clear_pointer(&file, g_key_file_free);
        }
    }
    close(fd);
    return file;
}

gboolean guardian_save_private(const char *path, GKeyFile *file)
{
    gsize size = 0;
    char *text = g_key_file_to_data(file, &size, NULL);
    const gboolean ok = g_file_set_contents_full(
        path, text, (gssize)size,
        G_FILE_SET_CONTENTS_CONSISTENT | G_FILE_SET_CONTENTS_DURABLE, 0600,
        NULL);

    g_free(text);
    return ok;
}
