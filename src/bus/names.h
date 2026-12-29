/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_BUS_NAMES_H
#define GUARDIAN_BUS_NAMES_H

/* The D-Bus interface between the service and the programs that control it. */
#define GUARDIAN_BUS_NAME "io.github.jeblad.Guardian"
#define GUARDIAN_BUS_PATH "/io/github/jeblad/Guardian"
#define GUARDIAN_BUS_INTERFACE "io.github.jeblad.Guardian"

#define GUARDIAN_ERROR_INVALID "io.github.jeblad.Guardian.Error.Invalid"
#define GUARDIAN_ERROR_NOT_AUTHORIZED \
    "io.github.jeblad.Guardian.Error.NotAuthorized"
#define GUARDIAN_ERROR_FAILED "io.github.jeblad.Guardian.Error.Failed"

/* The application ID of the settings application, and its desktop file. */
#define GUARDIAN_SETTINGS_ID "io.github.jeblad.Guardian.Settings"

/* The polkit action that every change requires. */
#define GUARDIAN_ACTION_CONFIGURE "io.github.jeblad.guardian.configure"

#endif
