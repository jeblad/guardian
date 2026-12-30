/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "agent/history.h"

#include <string.h>

void guardian_history_add(struct guardian_history *history, const char *text)
{
    if (history->count == GUARDIAN_HISTORY_MAX) {
        g_free(history->texts[0]);
        history->count--;
        memmove(history->texts, history->texts + 1,
                history->count * sizeof history->texts[0]);
    }
    history->texts[history->count] = g_strdup(text);
    history->position = history->count;
    history->count++;
}

void guardian_history_clear(struct guardian_history *history)
{
    for (guint i = 0; i < history->count; i++) {
        g_free(history->texts[i]);
    }
    *history = (struct guardian_history){0};
}

bool guardian_history_has_previous(const struct guardian_history *history)
{
    return history->position > 0;
}

bool guardian_history_has_next(const struct guardian_history *history)
{
    return history->position + 1 < history->count;
}

const char *guardian_history_last(struct guardian_history *history)
{
    if (history->count == 0) {
        return NULL;
    }
    history->position = history->count - 1;
    return history->texts[history->position];
}

const char *guardian_history_previous(struct guardian_history *history)
{
    return guardian_history_has_previous(history)
        ? history->texts[--history->position] : NULL;
}

const char *guardian_history_next(struct guardian_history *history)
{
    return guardian_history_has_next(history)
        ? history->texts[++history->position] : NULL;
}
