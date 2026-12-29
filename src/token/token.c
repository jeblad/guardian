/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "token/token.h"

#include "token/io.h"

#include <fcntl.h>
#include <sodium.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Block layout: nonce, encrypted payload, authentication tag. The payload is
 * the value followed by zeros. All of it looks random without the key. */
#define NONCE_SIZE crypto_aead_xchacha20poly1305_ietf_NPUBBYTES
#define TAG_SIZE crypto_aead_xchacha20poly1305_ietf_ABYTES
#define PAYLOAD_SIZE (GUARDIAN_TOKEN_BLOCK_SIZE - NONCE_SIZE - TAG_SIZE)

#define FILL_BLOCKS 256U
#define MAX_POSITION_ATTEMPTS 256U
#define STALE_SEARCH_LIMIT 256U

_Static_assert(GUARDIAN_TOKEN_KEY_SIZE
                   == crypto_aead_xchacha20poly1305_ietf_KEYBYTES,
               "block key size");
_Static_assert(sizeof(off_t) >= 8, "64-bit file offsets");

/* Authenticated together with the block, so that a valid block cannot be moved
 * or presented as another generation. The label includes the format version. */
struct context {
    uint8_t bytes[16 + 8 + 8];
};

static void encode_u64(uint8_t out[8], uint64_t value)
{
    for (unsigned i = 0; i < 8; i++) {
        out[i] = (uint8_t)(value >> (8 * i));
    }
}

static struct context make_context(uint64_t position, uint64_t sequence)
{
    struct context context = {.bytes = "guardian-token1"};

    encode_u64(context.bytes + 16, position);
    encode_u64(context.bytes + 24, sequence);
    return context;
}

bool guardian_token_init(void)
{
    return sodium_init() >= 0;
}

static bool valid_block_count(uint64_t count)
{
    return count >= GUARDIAN_TOKEN_MIN_BLOCKS
        && count <= GUARDIAN_TOKEN_MAX_BLOCKS;
}

bool guardian_token_position(const struct guardian_token_state *state,
                             uint64_t sequence, uint64_t *position)
{
    uint8_t input[8];
    uint8_t hash[32];
    uint64_t number = 0;

    if (!valid_block_count(state->block_count)) {
        return false;
    }
    encode_u64(input, sequence);
    if (crypto_generichash(hash, sizeof hash, input, sizeof input,
                           state->position_key,
                           sizeof state->position_key) != 0) {
        return false;
    }
    for (unsigned i = 0; i < 8; i++) {
        number |= (uint64_t)hash[i] << (8 * i);
    }
    *position = number % state->block_count;
    return true;
}

bool guardian_token_next_sequence(const struct guardian_token_state *state,
                                  uint64_t last, uint64_t keep, uint64_t *next)
{
    uint64_t kept;
    uint64_t candidate;

    if (last > UINT64_MAX - MAX_POSITION_ATTEMPTS
        || !guardian_token_position(state, keep, &kept)) {
        return false;
    }
    for (uint64_t i = 1; i <= MAX_POSITION_ATTEMPTS; i++) {
        if (!guardian_token_position(state, last + i, &candidate)) {
            return false;
        }
        const uint64_t distance =
            candidate > kept ? candidate - kept : kept - candidate;
        if (distance >= GUARDIAN_TOKEN_MIN_DISTANCE) {
            *next = last + i;
            return true;
        }
    }
    return false;
}

static bool write_record(int fd, const struct guardian_token_state *state,
                         const struct guardian_token_record *record)
{
    uint8_t block[GUARDIAN_TOKEN_BLOCK_SIZE];
    uint8_t payload[PAYLOAD_SIZE] = {0};
    uint64_t position;

    if (!guardian_token_position(state, record->sequence, &position)) {
        return false;
    }
    const struct context context = make_context(position, record->sequence);
    memcpy(payload, record->value, sizeof record->value);
    randombytes_buf(block, NONCE_SIZE);
    const bool encrypted = crypto_aead_xchacha20poly1305_ietf_encrypt(
        block + NONCE_SIZE, NULL, payload, sizeof payload, context.bytes,
        sizeof context.bytes, NULL, block, state->block_key) == 0;
    sodium_memzero(payload, sizeof payload);

    return encrypted
        && guardian_write_at(fd, block, sizeof block, position * sizeof block)
        && fsync(fd) == 0;
}

/* Returns true if the token holds an authentic block for the sequence number,
 * and gives the value in it. */
static bool read_record(int fd, const struct guardian_token_state *state,
                        uint64_t sequence, struct guardian_token_record *record)
{
    uint8_t block[GUARDIAN_TOKEN_BLOCK_SIZE];
    uint8_t payload[PAYLOAD_SIZE];
    uint64_t position;

    if (sequence == 0
        || !guardian_token_position(state, sequence, &position)
        || !guardian_read_at(fd, block, sizeof block, position * sizeof block)) {
        return false;
    }
    const struct context context = make_context(position, sequence);
    const bool ok = crypto_aead_xchacha20poly1305_ietf_decrypt(
        payload, NULL, NULL, block + NONCE_SIZE, sizeof block - NONCE_SIZE,
        context.bytes, sizeof context.bytes, block, state->block_key) == 0;
    if (ok) {
        record->sequence = sequence;
        memcpy(record->value, payload, sizeof record->value);
    }
    sodium_memzero(payload, sizeof payload);
    return ok;
}

static bool holds_record(int fd, const struct guardian_token_state *state,
                         const struct guardian_token_record *expected)
{
    struct guardian_token_record found;
    const bool ok = read_record(fd, state, expected->sequence, &found)
        && sodium_memcmp(found.value, expected->value, sizeof found.value) == 0;

    sodium_memzero(&found, sizeof found);
    return ok;
}

static int open_token(const char *path, int access_mode,
                      const struct guardian_token_state *state)
{
    struct stat info;
    /* O_NONBLOCK: do not hang if the path turns out to be a FIFO. */
    const int fd = open(path, access_mode | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);

    if (fd < 0) {
        return -1;
    }
    if (!valid_block_count(state->block_count) || fstat(fd, &info) != 0
        || !S_ISREG(info.st_mode) || info.st_size < 0
        || (uint64_t)info.st_size
               != state->block_count * GUARDIAN_TOKEN_BLOCK_SIZE) {
        close(fd);
        return -1;
    }
    return fd;
}

/* Finds the generation the token holds. The pending one comes first: it is
 * present if a rotation was interrupted after the token had been written. */
static enum guardian_token_result
check_token(int fd, const struct guardian_token_state *state,
            const struct guardian_token_record **held)
{
    struct guardian_token_record old;

    if (holds_record(fd, state, &state->pending)) {
        *held = &state->pending;
        return GUARDIAN_TOKEN_ACCEPTED;
    }
    if (holds_record(fd, state, &state->current)) {
        *held = &state->current;
        return GUARDIAN_TOKEN_ACCEPTED;
    }
    for (uint64_t back = 1;
         back <= STALE_SEARCH_LIMIT && back < state->current.sequence; back++) {
        if (read_record(fd, state, state->current.sequence - back, &old)) {
            sodium_memzero(&old, sizeof old);
            return GUARDIAN_TOKEN_STALE;
        }
    }
    return GUARDIAN_TOKEN_REJECTED;
}

enum guardian_token_result guardian_token_verify(const char *token_path,
                                                 const char *state_path)
{
    struct guardian_token_state state;
    const struct guardian_token_record *held = NULL;
    enum guardian_token_result result = GUARDIAN_TOKEN_ERROR;

    if (guardian_token_state_load(state_path, &state)) {
        const int fd = open_token(token_path, O_RDONLY, &state);
        if (fd >= 0) {
            result = check_token(fd, &state, &held);
            close(fd);
        }
    }
    guardian_token_state_wipe(&state);
    return result;
}

/* The order matters. The machine remembers the new value before it is written
 * to the token, and forgets the old one only after the new one has been read
 * back. The token is therefore accepted wherever this is interrupted. */
static bool replace_record(int fd, const char *state_path,
                           struct guardian_token_state *state,
                           const struct guardian_token_record *held)
{
    const uint64_t last = state->pending.sequence > state->current.sequence
        ? state->pending.sequence : state->current.sequence;
    struct guardian_token_record next;
    bool ok = guardian_token_next_sequence(state, last, held->sequence,
                                           &next.sequence);
    if (ok) {
        randombytes_buf(next.value, sizeof next.value);
        /* held may point to pending, so copy it before pending is replaced. */
        state->current = *held;
        state->pending = next;
        ok = guardian_token_state_save(state_path, state, true)
            && write_record(fd, state, &state->pending);
    }
    if (ok) {
        /* Ask the kernel to drop its cached copy, so that the block is read
         * from the device. This is a request, not a guarantee. */
        (void)posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
        ok = holds_record(fd, state, &state->pending);
    }
    if (ok) {
        state->current = state->pending;
        sodium_memzero(&state->pending, sizeof state->pending);
        ok = guardian_token_state_save(state_path, state, true);
    }
    sodium_memzero(&next, sizeof next);
    return ok;
}

enum guardian_token_result guardian_token_rotate(const char *token_path,
                                                 const char *state_path)
{
    struct guardian_token_state state;
    const struct guardian_token_record *held = NULL;
    enum guardian_token_result result = GUARDIAN_TOKEN_ERROR;

    if (guardian_token_state_load(state_path, &state)) {
        const int fd = open_token(token_path, O_RDWR, &state);
        if (fd >= 0) {
            result = check_token(fd, &state, &held);
            if (result == GUARDIAN_TOKEN_ACCEPTED
                && !replace_record(fd, state_path, &state, held)) {
                result = GUARDIAN_TOKEN_ERROR;
            }
            close(fd);
        }
    }
    guardian_token_state_wipe(&state);
    return result;
}

static bool fill_random(int fd, uint64_t block_count)
{
    static uint8_t chunk[FILL_BLOCKS * GUARDIAN_TOKEN_BLOCK_SIZE];

    for (uint64_t done = 0; done < block_count;) {
        const uint64_t left = block_count - done;
        const uint64_t count = left < FILL_BLOCKS ? left : FILL_BLOCKS;
        const size_t size = (size_t)count * GUARDIAN_TOKEN_BLOCK_SIZE;

        randombytes_buf(chunk, size);
        if (!guardian_write_at(fd, chunk, size,
                               done * GUARDIAN_TOKEN_BLOCK_SIZE)) {
            return false;
        }
        done += count;
    }
    return true;
}

bool guardian_token_enroll(const char *token_path, const char *state_path,
                           uint64_t block_count)
{
    struct guardian_token_state state = {.block_count = block_count};
    bool ok = false;

    if (!valid_block_count(block_count)) {
        return false;
    }
    const int fd = open(token_path, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) {
        return false;
    }
    randombytes_buf(state.position_key, sizeof state.position_key);
    randombytes_buf(state.block_key, sizeof state.block_key);
    randombytes_buf(state.current.value, sizeof state.current.value);
    state.current.sequence = 1;

    ok = fill_random(fd, block_count)
        && write_record(fd, &state, &state.current);
    ok = close(fd) == 0 && ok;
    ok = ok && guardian_token_state_save(state_path, &state, false);
    if (!ok) {
        /* O_EXCL guarantees that this is the file we created. */
        unlink(token_path);
    }
    guardian_token_state_wipe(&state);
    return ok;
}
