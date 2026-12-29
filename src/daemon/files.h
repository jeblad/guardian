/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_DAEMON_FILES_H
#define GUARDIAN_DAEMON_FILES_H

#include <glib.h>

/* Loads a key file that only the running user can access, or returns NULL.
 * *missing tells whether the reason was that there is no such file. */
GKeyFile *guardian_load_private(const char *path, gboolean *missing);

/* Saves atomically, with access for the running user only. */
gboolean guardian_save_private(const char *path, GKeyFile *file);

#endif
