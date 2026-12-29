/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_DAEMON_MONITOR_H
#define GUARDIAN_DAEMON_MONITOR_H

#include "core/key_watch.h"
#include "daemon/settings.h"

#include <stdbool.h>
#include <sys/types.h>

/* Follows the key, and locks the screen when it has been gone too long. */
struct guardian_monitor {
    const char *state_path;
    bool all_sessions;
    bool dry_run;
    struct guardian_settings settings;
    struct guardian_key_watch watch;
    dev_t device;
    bool key_present;
    unsigned lock_attempts_left;
};

/* Applies new settings. If the key file or the on/off setting has changed, the
 * monitor starts afresh and does not lock until the key has been seen. */
void guardian_monitor_apply(struct guardian_monitor *monitor,
                            const struct guardian_settings *settings);

/* Must be called regularly. Returns true if the visible status changed. */
bool guardian_monitor_poll(struct guardian_monitor *monitor);

#endif
