/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "check.h"
#include "core/question.h"

int main(void)
{
    struct guardian_question question = {0};

    /* Nothing has been asked. */
    CHECK(!guardian_question_expired(&question, 1000));
    CHECK(!guardian_question_answer(&question, 1000));

    /* Answered in time. */
    guardian_question_ask(&question, 5, 1000);
    CHECK(!guardian_question_expired(&question, 5999));
    CHECK(guardian_question_answer(&question, 5999));
    CHECK(!guardian_question_expired(&question, 9000));

    /* Asking again does not give more time, and the lock comes only once. */
    guardian_question_ask(&question, 5, 10000);
    guardian_question_ask(&question, 5, 14000);
    CHECK(!guardian_question_answer(&question, 15000));
    CHECK(guardian_question_expired(&question, 15000));
    CHECK(!guardian_question_expired(&question, 15001));

    /* The clock runs backwards. */
    guardian_question_ask(&question, 5, 20000);
    CHECK(!guardian_question_answer(&question, 19999));
    CHECK(guardian_question_expired(&question, 19999));

    /* The time to answer ends when the screen is dimmed. */
    CHECK(guardian_question_wait(600, 45) == 555);
    CHECK(guardian_question_wait(300, 120) == 180);
    /* The screen is never dimmed, or too soon. */
    CHECK(guardian_question_wait(0, 45) == 255);
    CHECK(guardian_question_wait(60, 120) == 30);
    CHECK(guardian_question_wait(1, 5) == 1);
    CHECK(guardian_question_wait(UINT32_MAX, 5) == UINT32_MAX - 5);
    return EXIT_SUCCESS;
}
