/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "daemon/pin.h"

#include <glib.h>
#include <string.h>

#ifdef GUARDIAN_HAVE_PWQUALITY
#include <pwquality.h>
#endif

#define BITS_MASK 0x0fU

bool guardian_pin_is_short(const char *text, uint32_t password_length)
{
    return g_utf8_validate(text, -1, NULL)
        && g_utf8_strlen(text, -1) < (glong)password_length;
}

static bool hash_bits(const char *text, const uint8_t *salt, uint8_t *bits)
{
    uint8_t hash[crypto_pwhash_BYTES_MIN];

    if (sodium_init() < 0
        || crypto_pwhash(hash, sizeof hash, text, strlen(text), salt,
                         crypto_pwhash_OPSLIMIT_MODERATE,
                         crypto_pwhash_MEMLIMIT_MODERATE,
                         crypto_pwhash_ALG_ARGON2ID13) != 0) {
        return false;
    }
    *bits = hash[0] & BITS_MASK;
    /* The rest would reveal far more about the PIN. */
    sodium_memzero(hash, sizeof hash);
    return true;
}

bool guardian_pin_make_bits(const char *pin, struct guardian_pin_bits *check)
{
    if (sodium_init() < 0) {
        return false;
    }
    randombytes_buf(check->salt, sizeof check->salt);
    return hash_bits(pin, check->salt, &check->bits);
}

bool guardian_pin_has_bits(const char *text,
                           const struct guardian_pin_bits *check)
{
    uint8_t bits = 0;

    return hash_bits(text, check->salt, &bits) && bits == check->bits;
}

#ifdef GUARDIAN_HAVE_PWQUALITY
/* The library is often installed only to show how strong a password is. The PAM
 * module is what enforces the limit. */
static bool is_enforced(void)
{
    static const char *const directories[] = {
        "/usr/lib/" GUARDIAN_ARCHITECTURE "/security", "/usr/lib/security",
        "/usr/lib64/security"
    };

    for (size_t i = 0; i < G_N_ELEMENTS(directories); i++) {
        char *path =
            g_build_filename(directories[i], "pam_pwquality.so", NULL);
        const bool found = g_file_test(path, G_FILE_TEST_IS_REGULAR);
        g_free(path);
        if (found) {
            return true;
        }
    }
    return false;
}

uint32_t guardian_password_length(void)
{
    pwquality_settings_t *settings =
        is_enforced() ? pwquality_default_settings() : NULL;
    void *details = NULL;
    int length = 0;

    if (settings == NULL) {
        return 0;
    }
    if (pwquality_read_config(settings, NULL, &details) != 0
        || pwquality_get_int_value(settings, PWQ_SETTING_MIN_LENGTH, &length)
            != 0
        || length < (int)GUARDIAN_PASSWORD_LENGTH_MIN
        || length > (int)GUARDIAN_PASSWORD_LENGTH_MAX) {
        length = 0;
    }
    pwquality_free_settings(settings);
    return (uint32_t)length;
}
#else
uint32_t guardian_password_length(void)
{
    return 0;
}
#endif
