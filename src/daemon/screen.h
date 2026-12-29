/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_DAEMON_SCREEN_H
#define GUARDIAN_DAEMON_SCREEN_H

#include <stdbool.h>

/* Locks graphical sessions through logind. This is the only thing Guardian
 * does to the machine.
 *
 * With all_sessions, every session on the machine is locked, which requires
 * privileges. Otherwise only the session of the running user is. */
bool guardian_screen_lock(bool all_sessions);

/* Returns true if logind reports that the sessions are locked. */
bool guardian_screen_is_locked(bool all_sessions);

#endif
