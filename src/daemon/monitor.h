/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_DAEMON_MONITOR_H
#define GUARDIAN_DAEMON_MONITOR_H

#include "core/key_watch.h"
#include "daemon/keys.h"
#include "daemon/settings.h"
#include "daemon/volumes.h"

#include <stdbool.h>

/* Follows the memory keys, and locks the screen when all of them have been gone
 * too long. The session is held open as long as at least one is connected. */
struct guardian_monitor {
    bool all_sessions;
    bool dry_run;
    struct guardian_settings settings;
    struct guardian_keys keys;
    struct guardian_volumes volumes;
    struct guardian_key_watch watch;
    unsigned lock_attempts_left;
};

/* Applies new settings. If memory keys are turned on or off, the monitor starts
 * afresh and does not lock until a key has been seen. */
void guardian_monitor_apply(struct guardian_monitor *monitor,
                            const struct guardian_settings *settings);

/* Forgets a key. This never locks the screen: it is a deliberate change. */
bool guardian_monitor_remove_key(struct guardian_monitor *monitor,
                                 struct guardian_key *key);

bool guardian_monitor_has_key(const struct guardian_monitor *monitor);

/* Must be called regularly. Returns true if the visible status changed. */
bool guardian_monitor_poll(struct guardian_monitor *monitor);

#endif
