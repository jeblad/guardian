/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "core/question.h"

/* A clock that runs backwards must not give the user more time. */
static bool in_time(const struct guardian_question *question, uint64_t now_ms)
{
    return now_ms >= question->asked_ms && now_ms < question->deadline_ms;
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
