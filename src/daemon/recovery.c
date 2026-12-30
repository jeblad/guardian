/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "daemon/recovery.h"

#include "daemon/files.h"

#include <string.h>

#define GROUP "recovery"
#define CHARACTERS 25U
#define GROUP_LENGTH 5U
/* Time to store a new code: 15 minutes. */
#define PENDING_TIME_US (15 * 60 * G_USEC_PER_SEC)

/* No I, L, O or U, which are easily misread. */
static const char alphabet[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
_Static_assert(sizeof alphabet - 1 == 32, "five bits per character");

/* Reduces what the user typed to the characters of the code. */
static bool normalize(const char *text, char code[CHARACTERS + 1])
{
    size_t length = 0;

    for (; *text != '\0'; text++) {
        char character = g_ascii_toupper(*text);
        if (character == '-' || character == ' ') {
            continue;
        }
        if (character == 'O') {
            character = '0';
        } else if (character == 'I' || character == 'L') {
            character = '1';
        }
        if (length == CHARACTERS || strchr(alphabet, character) == NULL) {
            return false;
        }
        code[length++] = character;
    }
    code[length] = '\0';
    return length == CHARACTERS;
}

static bool matches(const char *hash, const char *text)
{
    char code[CHARACTERS + 1];
    const bool ok = hash[0] != '\0' && sodium_init() >= 0
        && normalize(text, code)
        && crypto_pwhash_str_verify(hash, code, CHARACTERS) == 0;

    sodium_memzero(code, sizeof code);
    return ok;
}

bool guardian_recovery_load(const char *path,
                            struct guardian_recovery *recovery)
{
    gboolean missing = FALSE;

    *recovery = (struct guardian_recovery){0};
    GKeyFile *file = guardian_load_private(path, &missing);
    if (file == NULL) {
        return missing;
    }
    char *hash = g_key_file_get_string(file, GROUP, "hash", NULL);
    const gint64 created = g_key_file_get_int64(file, GROUP, "created", NULL);
    const bool ok = hash != NULL && created > 0
        && g_str_has_prefix(hash, crypto_pwhash_STRPREFIX)
        && g_strlcpy(recovery->hash, hash, sizeof recovery->hash)
            < sizeof recovery->hash;
    if (ok) {
        recovery->created = created;
    }
    g_free(hash);
    g_key_file_free(file);
    return ok;
}

bool guardian_recovery_renew(struct guardian_recovery *recovery,
                             char code[GUARDIAN_RECOVERY_CODE_SIZE])
{
    char plain[CHARACTERS + 1] = "";
    char *next = code;

    if (sodium_init() < 0) {
        return false;
    }
    for (size_t i = 0; i < CHARACTERS; i++) {
        plain[i] = alphabet[randombytes_uniform(sizeof alphabet - 1)];
        if (i > 0 && i % GROUP_LENGTH == 0) {
            *next++ = '-';
        }
        *next++ = plain[i];
    }
    *next = '\0';
    /* The code cannot be guessed, so the fast parameters are sufficient. */
    const bool ok = crypto_pwhash_str(recovery->pending, plain, CHARACTERS,
                                      crypto_pwhash_OPSLIMIT_INTERACTIVE,
                                      crypto_pwhash_MEMLIMIT_INTERACTIVE) == 0;
    recovery->pending_since = g_get_monotonic_time();
    sodium_memzero(plain, sizeof plain);
    if (!ok) {
        recovery->pending[0] = '\0';
        sodium_memzero(code, GUARDIAN_RECOVERY_CODE_SIZE);
    }
    return ok;
}

bool guardian_recovery_confirm(struct guardian_recovery *recovery,
                               const char *path, const char *code)
{
    if (g_get_monotonic_time() - recovery->pending_since > PENDING_TIME_US) {
        recovery->pending[0] = '\0';
    }
    if (!matches(recovery->pending, code)) {
        return false;
    }
    const gint64 now = g_get_real_time() / G_USEC_PER_SEC;
    GKeyFile *file = g_key_file_new();
    g_key_file_set_string(file, GROUP, "hash", recovery->pending);
    g_key_file_set_int64(file, GROUP, "created", now);
    const bool ok = guardian_save_private(path, file);
    g_key_file_free(file);
    if (ok) {
        memcpy(recovery->hash, recovery->pending, sizeof recovery->hash);
        recovery->created = now;
        recovery->pending[0] = '\0';
    }
    return ok;
}

bool guardian_recovery_verify(const struct guardian_recovery *recovery,
                              const char *code)
{
    return recovery->created > 0 && matches(recovery->hash, code);
}
