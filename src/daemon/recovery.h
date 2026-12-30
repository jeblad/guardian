/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_DAEMON_RECOVERY_H
#define GUARDIAN_DAEMON_RECOVERY_H

#include <glib.h>
#include <sodium.h>
#include <stdbool.h>
#include <stdint.h>

/* Five groups of five characters, separated by hyphens: 125 bits. */
#define GUARDIAN_RECOVERY_CODE_SIZE 30U

/* The recovery code is for users who have lost their keys. Only a hash of it is
 * kept. A new code is pending until the user has confirmed that it is stored
 * somewhere, and the old one is valid until then. */
struct guardian_recovery {
    int64_t created; /* 0 if there is no valid code. */
    char hash[crypto_pwhash_STRBYTES];
    char pending[crypto_pwhash_STRBYTES];
    gint64 pending_since;
};

/* A missing file means that there is no code. Returns false if the file is
 * damaged or can be accessed by others. */
bool guardian_recovery_load(const char *path,
                            struct guardian_recovery *recovery);

/* Makes a new, pending code. The caller must wipe it after use. */
bool guardian_recovery_renew(struct guardian_recovery *recovery,
                             char code[GUARDIAN_RECOVERY_CODE_SIZE]);

/* Makes the pending code valid, if this is it. */
bool guardian_recovery_confirm(struct guardian_recovery *recovery,
                               const char *path, const char *code);

/* Whether this is the valid code. Tolerates lower case letters, missing or extra
 * hyphens and spaces, and characters that are easily confused. */
bool guardian_recovery_verify(const struct guardian_recovery *recovery,
                              const char *code);

#endif
