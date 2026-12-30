/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_CORE_QUESTION_H
#define GUARDIAN_CORE_QUESTION_H

#include <stdbool.h>
#include <stdint.h>

/* Soft locking: the user is asked for a response, and the session is locked if
 * there is none. Like the key watch, this has no clock of its own. */
struct guardian_question {
    bool open;
    uint64_t asked_ms;
    uint64_t deadline_ms;
};

/* Asks the user. A question that is already open keeps its deadline. */
void guardian_question_ask(struct guardian_question *question, uint32_t seconds,
                           uint64_t now_ms);

/* The user responded. Returns false if that was too late. */
bool guardian_question_answer(struct guardian_question *question,
                              uint64_t now_ms);

/* Returns true exactly once if there was no response in time, when the session
 * must be locked. */
bool guardian_question_expired(struct guardian_question *question,
                               uint64_t now_ms);

#endif
