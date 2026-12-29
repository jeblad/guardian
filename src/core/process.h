/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_CORE_PROCESS_H
#define GUARDIAN_CORE_PROCESS_H

#include <stdbool.h>

/* Restricts the running process: no core dumps, no debugger attachment by
 * unprivileged processes, and no gaining of new privileges. Returns false if
 * any restriction could not be applied. */
bool guardian_process_restrict(void);

#endif
