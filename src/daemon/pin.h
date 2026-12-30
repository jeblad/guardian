/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_DAEMON_PIN_H
#define GUARDIAN_DAEMON_PIN_H

#include <sodium.h>
#include <stdbool.h>
#include <stdint.h>

/* The login has one text field, for a PIN or a password. A password must not be
 * sent to a security key as a PIN, since the key blocks itself after a few wrong
 * PINs. These are the ways to tell them apart. */

#define GUARDIAN_PASSWORD_LENGTH_MIN 5U
#define GUARDIAN_PASSWORD_LENGTH_MAX 64U

/* Four bits of a slow, salted hash of the PIN. Another text has the same bits in
 * one case out of 16. */
struct guardian_pin_bits {
    uint8_t salt[crypto_pwhash_SALTBYTES];
    uint8_t bits;
};

/* Whether the text is shorter than any password, and therefore a PIN. */
bool guardian_pin_is_short(const char *text, uint32_t password_length);

/* Both take a noticeable time. */
bool guardian_pin_make_bits(const char *pin, struct guardian_pin_bits *check);
bool guardian_pin_has_bits(const char *text,
                           const struct guardian_pin_bits *check);

/* The minimum password length that the system enforces, or 0 if it is not known
 * to enforce any. */
uint32_t guardian_password_length(void);

#endif
