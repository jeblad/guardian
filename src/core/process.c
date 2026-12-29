/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "core/process.h"

#include <sys/prctl.h>
#include <sys/resource.h>

bool guardian_process_restrict(void)
{
    const struct rlimit no_core = {0, 0};

    return setrlimit(RLIMIT_CORE, &no_core) == 0
        && prctl(PR_SET_DUMPABLE, 0L, 0L, 0L, 0L) == 0
        && prctl(PR_SET_NO_NEW_PRIVS, 1L, 0L, 0L, 0L) == 0;
}
