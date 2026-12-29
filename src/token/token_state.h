/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_TOKEN_STATE_H
#define GUARDIAN_TOKEN_STATE_H

#include <stdbool.h>
#include <stdint.h>

#define GUARDIAN_TOKEN_KEY_SIZE 32U
#define GUARDIAN_TOKEN_VALUE_SIZE 32U

/* One generation of the token: the sequence number decides where the block
 * is, and the value is what the block must contain. Sequence 0 means none. */
struct guardian_token_record {
    uint64_t sequence;
    uint8_t value[GUARDIAN_TOKEN_VALUE_SIZE];
};

/* What the machine remembers about an enrolled token. Contains secrets. */
struct guardian_token_state {
    uint8_t position_key[GUARDIAN_TOKEN_KEY_SIZE];
    uint8_t block_key[GUARDIAN_TOKEN_KEY_SIZE];
    uint64_t block_count;
    struct guardian_token_record current;
    struct guardian_token_record pending;
};

/* Loads the state. Fails unless it is an intact regular file that is owned by
 * the running user and inaccessible to all others. */
bool guardian_token_state_load(const char *path,
                               struct guardian_token_state *state);

/* Saves the state atomically: after a crash, either the old or the new state
 * is in place. Refuses to replace an existing file unless replace is set. */
bool guardian_token_state_save(const char *path,
                               const struct guardian_token_state *state,
                               bool replace);

void guardian_token_state_wipe(struct guardian_token_state *state);

#endif
