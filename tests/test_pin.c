/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "check.h"
#include "daemon/pin.h"

int main(void)
{
    struct guardian_pin_bits check;
    char text[8];
    int alike = 0;

    /* Characters are counted, not bytes. */
    CHECK(guardian_pin_is_short("1234", 5));
    CHECK(!guardian_pin_is_short("12345", 5));
    CHECK(guardian_pin_is_short("æøåæ", 5));
    CHECK(!guardian_pin_is_short("1234", 0));
    CHECK(!guardian_pin_is_short("\xff", 5));

    /* The right PIN is always recognized, and most other texts are not. By
     * chance, 7 of 8 happens about once in 30 million runs. */
    CHECK(guardian_pin_make_bits("123456", &check));
    CHECK(check.bits < 16);
    CHECK(guardian_pin_has_bits("123456", &check));
    for (int i = 0; i < 8; i++) {
        snprintf(text, sizeof text, "%d", 200000 + i);
        alike += guardian_pin_has_bits(text, &check) ? 1 : 0;
    }
    CHECK(alike < 7);
    return EXIT_SUCCESS;
}
