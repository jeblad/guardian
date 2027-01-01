/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "core/question.h"

/* As if the desktop dimmed the screen after this time, when it never does. */
#define NEVER_BLANK_SECONDS 300U

/* A clock that runs backwards must not give the user more time. */
static bool in_time(const struct guardian_question *question, uint64_t now_ms)
{
    return now_ms >= question->asked_ms && now_ms < question->deadline_ms;
}

uint32_t guardian_question_wait(uint32_t blank_seconds, uint32_t answer_seconds)
{
    const uint32_t blank =
        blank_seconds > 0 ? blank_seconds : NEVER_BLANK_SECONDS;
    const uint32_t half = blank / 2;

    /* If the screen is dimmed very soon, the user must not be asked all the
     * time. The lock then comes a little after the screen is black. */
    return answer_seconds < blank - half ? blank - answer_seconds : blank - half;
}

void guardian_question_ask(struct guardian_question *question, uint32_t seconds,
                           uint64_t now_ms)
{
    if (!question->open) {
        *question = (struct guardian_question){
            .open = true,
            .asked_ms = now_ms,
            .deadline_ms = now_ms + (uint64_t)seconds * 1000U
        };
    }
}

bool guardian_question_answer(struct guardian_question *question,
                              uint64_t now_ms)
{
    if (!question->open || !in_time(question, now_ms)) {
        return false;
    }
    *question = (struct guardian_question){0};
    return true;
}

bool guardian_question_expired(struct guardian_question *question,
                               uint64_t now_ms)
{
    if (!question->open || in_time(question, now_ms)) {
        return false;
    }
    *question = (struct guardian_question){0};
    return true;
}
