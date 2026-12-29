/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "token/token_state.h"

#include "token/io.h"

#include <fcntl.h>
#include <libgen.h>
#include <limits.h>
#include <sodium.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* File layout, integers in little-endian byte order:
 *   magic, position key, block key, block count,
 *   current sequence, current value, pending sequence, pending value,
 *   digest of everything before it.
 * The digest detects damage. Protection against tampering comes from the
 * ownership and permissions of the file. */
static const uint8_t magic[8] = {'G', 'R', 'D', 'T', 'O', 'K', '0', '1'};

enum {
    DIGEST_SIZE = 32,
    BODY_SIZE = 8 + 2 * GUARDIAN_TOKEN_KEY_SIZE + 8
              + 2 * (8 + GUARDIAN_TOKEN_VALUE_SIZE),
    FILE_SIZE = BODY_SIZE + DIGEST_SIZE
};

static uint8_t *put(uint8_t *out, const void *data, size_t size)
{
    memcpy(out, data, size);
    return out + size;
}

static uint8_t *put_u64(uint8_t *out, uint64_t value)
{
    for (unsigned i = 0; i < 8; i++) {
        out[i] = (uint8_t)(value >> (8 * i));
    }
    return out + 8;
}

static const uint8_t *get(const uint8_t *in, void *data, size_t size)
{
    memcpy(data, in, size);
    return in + size;
}

static const uint8_t *get_u64(const uint8_t *in, uint64_t *value)
{
    *value = 0;
    for (unsigned i = 0; i < 8; i++) {
        *value |= (uint64_t)in[i] << (8 * i);
    }
    return in + 8;
}

static bool digest(const uint8_t *body, uint8_t out[DIGEST_SIZE])
{
    return crypto_generichash(out, DIGEST_SIZE, body, BODY_SIZE, NULL, 0) == 0;
}

void guardian_token_state_wipe(struct guardian_token_state *state)
{
    sodium_memzero(state, sizeof *state);
}

bool guardian_token_state_load(const char *path,
                               struct guardian_token_state *state)
{
    uint8_t file[FILE_SIZE];
    uint8_t expected[DIGEST_SIZE];
    struct stat info;
    bool ok = false;

    guardian_token_state_wipe(state);
    /* O_NONBLOCK: do not hang if the path turns out to be a FIFO. */
    const int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) {
        return false;
    }
    if (fstat(fd, &info) == 0 && S_ISREG(info.st_mode)
        && info.st_uid == geteuid() && (info.st_mode & 077) == 0
        && info.st_size == FILE_SIZE
        && guardian_read_at(fd, file, sizeof file, 0)
        && memcmp(file, magic, sizeof magic) == 0
        && digest(file, expected)
        && sodium_memcmp(expected, file + BODY_SIZE, DIGEST_SIZE) == 0) {
        const uint8_t *in = file + sizeof magic;
        in = get(in, state->position_key, sizeof state->position_key);
        in = get(in, state->block_key, sizeof state->block_key);
        in = get_u64(in, &state->block_count);
        in = get_u64(in, &state->current.sequence);
        in = get(in, state->current.value, sizeof state->current.value);
        in = get_u64(in, &state->pending.sequence);
        get(in, state->pending.value, sizeof state->pending.value);
        ok = true;
    }
    sodium_memzero(file, sizeof file);
    close(fd);
    return ok;
}

static bool sync_parent(const char *path)
{
    char copy[PATH_MAX];

    if (snprintf(copy, sizeof copy, "%s", path) >= (int)sizeof copy) {
        return false;
    }
    const int fd = open(dirname(copy), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) {
        return false;
    }
    const bool ok = fsync(fd) == 0;
    close(fd);
    return ok;
}

bool guardian_token_state_save(const char *path,
                               const struct guardian_token_state *state,
                               bool replace)
{
    uint8_t file[FILE_SIZE];
    char temporary[PATH_MAX];

    const int length = snprintf(temporary, sizeof temporary, "%s.XXXXXX", path);
    if (length < 0 || length >= (int)sizeof temporary) {
        return false;
    }

    uint8_t *out = put(file, magic, sizeof magic);
    out = put(out, state->position_key, sizeof state->position_key);
    out = put(out, state->block_key, sizeof state->block_key);
    out = put_u64(out, state->block_count);
    out = put_u64(out, state->current.sequence);
    out = put(out, state->current.value, sizeof state->current.value);
    out = put_u64(out, state->pending.sequence);
    out = put(out, state->pending.value, sizeof state->pending.value);

    bool ok = digest(file, out);
    /* mkostemp() creates the file with mode 0600. */
    const int fd = ok ? mkostemp(temporary, O_CLOEXEC) : -1;
    ok = fd >= 0;
    if (ok) {
        ok = guardian_write_at(fd, file, sizeof file, 0) && fsync(fd) == 0;
        ok = close(fd) == 0 && ok;
        ok = ok && renameat2(AT_FDCWD, temporary, AT_FDCWD, path,
                             replace ? 0U : RENAME_NOREPLACE) == 0;
        if (!ok) {
            unlink(temporary);
        }
        ok = ok && sync_parent(path);
    }
    sodium_memzero(file, sizeof file);
    return ok;
}
