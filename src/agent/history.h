/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_AGENT_HISTORY_H
#define GUARDIAN_AGENT_HISTORY_H

#include <glib.h>
#include <stdbool.h>

/* The messages that have been shown, from the oldest to the newest, and a
 * position among them. It is only kept in memory. */
#define GUARDIAN_HISTORY_MAX 50

struct guardian_history {
    char *texts[GUARDIAN_HISTORY_MAX];
    guint count;
    guint position; /* The one shown last, or count if none has been chosen. */
};

/* Adds a message. The previous one is then this one, so that it can be read
 * again after it has disappeared. */
void guardian_history_add(struct guardian_history *history, const char *text);
void guardian_history_clear(struct guardian_history *history);

bool guardian_history_has_previous(const struct guardian_history *history);
bool guardian_history_has_next(const struct guardian_history *history);

/* Move, and return the message, or NULL if there is none in that direction. */
const char *guardian_history_previous(struct guardian_history *history);
const char *guardian_history_next(struct guardian_history *history);

#endif
