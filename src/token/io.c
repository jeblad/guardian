/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "token/io.h"

#include <errno.h>
#include <unistd.h>

bool guardian_read_at(int fd, void *buffer, size_t size, uint64_t offset)
{
    uint8_t *bytes = buffer;

    while (size > 0) {
        const ssize_t n = pread(fd, bytes, size, (off_t)offset);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            return false;
        }
        bytes += n;
        size -= (size_t)n;
        offset += (uint64_t)n;
    }
    return true;
}

bool guardian_write_at(int fd, const void *buffer, size_t size, uint64_t offset)
{
    const uint8_t *bytes = buffer;

    while (size > 0) {
        const ssize_t n = pwrite(fd, bytes, size, (off_t)offset);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            return false;
        }
        bytes += n;
        size -= (size_t)n;
        offset += (uint64_t)n;
    }
    return true;
}
