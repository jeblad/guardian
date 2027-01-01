/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_DAEMON_MONITOR_H
#define GUARDIAN_DAEMON_MONITOR_H

#include "core/key_watch.h"
#include "daemon/keys.h"
#include "daemon/peripherals.h"
#include "daemon/security.h"
#include "core/question.h"
#include "core/switch.h"
#include "daemon/settings.h"
#include "daemon/volumes.h"

#include <stdbool.h>

/* Devices of one kind: those the user has registered, and no others may be used, and
 * those that are connected. */
struct guardian_allowlist {
    struct guardian_keys allowed;
    struct guardian_peripherals connected;
};

enum { GUARDIAN_CAMERAS, GUARDIAN_INPUTS, GUARDIAN_ALLOWLISTS };

/* Follows the keys, and locks the screen when all of them have been gone too
 * long. The session is held open as long as at least one is connected. */
struct guardian_monitor {
    bool all_sessions;
    bool dry_run;
    bool never_locks; /* Simulated in a dry run: the desktop does not lock. */
    struct guardian_settings settings;
    struct guardian_keys memory_keys;
    struct guardian_volumes volumes;
    struct guardian_keys security_keys;
    struct guardian_security_devices devices;
    struct guardian_allowlist lists[GUARDIAN_ALLOWLISTS];
    struct guardian_key_watch watch;
    struct guardian_question question;
    struct guardian_switch change;
    bool unsaved; /* A switch has changed in the settings. */
    unsigned lock_attempts_left;
    bool key_inserted; /* Since the last poll. */
    bool lock_failed; /* The last lock was never confirmed. */
};

void guardian_monitor_apply(struct guardian_monitor *monitor,
                            const struct guardian_settings *settings);

/* Finds a key or a peripheral, and optionally the list it is in. */
struct guardian_key *guardian_monitor_find_key(struct guardian_monitor *monitor,
                                               const char *id,
                                               struct guardian_keys **list);

/* Forgets a key or a peripheral. This never locks the screen: it is a deliberate
 * change. */
bool guardian_monitor_remove_key(struct guardian_monitor *monitor,
                                 const char *id);

bool guardian_monitor_has_key(const struct guardian_monitor *monitor);

/* The switches as they are, or as they will be when the user has unlocked the
 * screen. */
struct guardian_switches
guardian_monitor_wanted(const struct guardian_monitor *monitor);

/* Locks the screen, and changes the switches when the user has unlocked it.
 * Returns false if there is nothing to change. */
bool guardian_monitor_switch(struct guardian_monitor *monitor,
                             struct guardian_switches wanted);

/* Asks the user for a response. The screen is locked if there is none in time,
 * whether or not anything was able to show the question. Returns false if
 * Guardian is turned off. */
bool guardian_monitor_ask(struct guardian_monitor *monitor);
/* The same when the user has been inactive. Returns false without asking if a key
 * is connected, since removing it will tell that the user leaves, or if the
 * screen already is locked. */
bool guardian_monitor_ask_idle(struct guardian_monitor *monitor);
/* Returns false if there was no question, or the response was too late. */
bool guardian_monitor_answer(struct guardian_monitor *monitor);

/* Must be called regularly. Returns true if the visible status changed. */
bool guardian_monitor_poll(struct guardian_monitor *monitor);

#endif
