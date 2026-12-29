/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_TOKEN_IO_H
#define GUARDIAN_TOKEN_IO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Transfer exactly size bytes, or return false. */
bool guardian_read_at(int fd, void *buffer, size_t size, uint64_t offset);
bool guardian_write_at(int fd, const void *buffer, size_t size, uint64_t offset);

#endif
