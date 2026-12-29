/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_TOKEN_TOKEN_H
#define GUARDIAN_TOKEN_TOKEN_H

#include "token/token_state.h"

#include <stdbool.h>
#include <stdint.h>

/* A memory stick used as a key; see the specification, section 2.2.
 *
 * The token is a file filled with random data. One encrypted block in it holds
 * the current value. Its position follows from a secret on the machine and a
 * sequence number, and both position and value change at every rotation. A copy
 * of the token therefore stops matching once either of the two has been used.
 *
 * Only one process at a time may use a given state file. */

#define GUARDIAN_TOKEN_BLOCK_SIZE 4096U
/* A new block is written at least this far from the current one, since a
 * memory stick may rewrite a large area internally: 4 MiB. */
#define GUARDIAN_TOKEN_MIN_DISTANCE 1024U
#define GUARDIAN_TOKEN_MIN_BLOCKS (4U * GUARDIAN_TOKEN_MIN_DISTANCE)
#define GUARDIAN_TOKEN_MAX_BLOCKS (1U << 20)

/* Only GUARDIAN_TOKEN_ACCEPTED means success. Zero is a failure on purpose. */
enum guardian_token_result {
    GUARDIAN_TOKEN_ERROR = 0, /* The token or the state could not be used. */
    GUARDIAN_TOKEN_REJECTED,  /* Not the enrolled token. */
    GUARDIAN_TOKEN_STALE,     /* An outdated token: a copy may have been used. */
    GUARDIAN_TOKEN_ACCEPTED
};

/* Must be called once, before any other function here. */
bool guardian_token_init(void);

/* Creates a token and its state. Neither file may exist beforehand. */
bool guardian_token_enroll(const char *token_path, const char *state_path,
                           uint64_t block_count);

/* Checks the token without changing anything. For a key that is reinserted
 * during a session. */
enum guardian_token_result guardian_token_verify(const char *token_path,
                                                 const char *state_path);

/* Checks the token and replaces its value. For login, after the password has
 * been approved. Accepts the token only if the new value is safely stored, so
 * a write-protected copy cannot avoid being detected. */
enum guardian_token_result guardian_token_rotate(const char *token_path,
                                                 const char *state_path);

/* The block number for a sequence number. */
bool guardian_token_position(const struct guardian_token_state *state,
                             uint64_t sequence, uint64_t *position);

/* Finds the first sequence number after last whose block is far enough from
 * the block of the sequence number keep. */
bool guardian_token_next_sequence(const struct guardian_token_state *state,
                                  uint64_t last, uint64_t keep, uint64_t *next);

#endif
