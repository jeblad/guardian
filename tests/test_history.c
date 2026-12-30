/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "agent/history.h"
#include "check.h"

#include <stdio.h>

int main(void)
{
    struct guardian_history history = {0};

    CHECK(guardian_history_previous(&history) == NULL);
    CHECK(guardian_history_next(&history) == NULL);

    guardian_history_add(&history, "one");
    guardian_history_add(&history, "two");
    guardian_history_add(&history, "three");
    /* The last message can be read again. */
    CHECK(!guardian_history_has_next(&history));
    CHECK(g_str_equal(guardian_history_previous(&history), "three"));
    CHECK(!guardian_history_has_next(&history));
    CHECK(g_str_equal(guardian_history_previous(&history), "two"));
    CHECK(g_str_equal(guardian_history_previous(&history), "one"));
    CHECK(!guardian_history_has_previous(&history));
    CHECK(guardian_history_previous(&history) == NULL);
    CHECK(g_str_equal(guardian_history_next(&history), "two"));

    /* A new message starts from the end again. */
    guardian_history_add(&history, "four");
    CHECK(g_str_equal(guardian_history_previous(&history), "four"));

    /* The oldest messages are forgotten. */
    for (int i = 0; i < GUARDIAN_HISTORY_MAX + 5; i++) {
        char text[16];
        CHECK(snprintf(text, sizeof text, "%d", i) > 0);
        guardian_history_add(&history, text);
    }
    CHECK(history.count == GUARDIAN_HISTORY_MAX);
    CHECK(g_str_equal(history.texts[0], "5"));
    CHECK(g_str_equal(guardian_history_previous(&history), "54"));

    guardian_history_clear(&history);
    CHECK(!guardian_history_has_previous(&history));
    return EXIT_SUCCESS;
}
