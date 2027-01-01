/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_APP_RECOVERY_H
#define GUARDIAN_APP_RECOVERY_H

#include <adwaita.h>
#include <stdbool.h>

/* The row for the recovery code. */
struct guardian_recovery_row {
    AdwToastOverlay *toasts;
    GDBusProxy *service; /* NULL when the service is not running. */
    gint64 created;      /* When the valid code was made, or 0. */
    char *code;          /* A new code, while it is shown. */
    bool busy;
    AdwActionRow *row;
    GtkButton *button;
};

GtkWidget *guardian_recovery_build(struct guardian_recovery_row *recovery,
                                   AdwToastOverlay *toasts);

/* Shows the state of the service. The row does not own the service. */
void guardian_recovery_update(struct guardian_recovery_row *recovery,
                              GDBusProxy *service, gint64 created);

#endif
