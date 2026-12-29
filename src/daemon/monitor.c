/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "daemon/monitor.h"

#include "daemon/screen.h"
#include "token/token.h"

#include <glib.h>
#include <libintl.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <time.h>
#include <unistd.h>

#define _(text) gettext(text)

/* How many polls to wait for the desktop to confirm the lock. There has to be
 * a limit: a desktop that never confirms would otherwise be locked over and
 * over again, and the user could not get in. */
#define LOCK_ATTEMPTS 20U

/* Includes time spent suspended. */
static uint64_t now_ms(void)
{
    struct timespec now;

    if (clock_gettime(CLOCK_BOOTTIME, &now) != 0) {
        return 0;
    }
    return (uint64_t)now.tv_sec * 1000U + (uint64_t)now.tv_nsec / 1000000U;
}

/* After a stick has been pulled out, the kernel may still answer from its cache
 * until the file system is unmounted. The device itself is gone from sysfs at
 * once. File systems without a device of their own have major number 0. */
static bool device_exists(dev_t device)
{
    char path[64];

    if (major(device) == 0) {
        return true;
    }
    g_snprintf(path, sizeof path, "/sys/dev/block/%u:%u", major(device),
               minor(device));
    return access(path, F_OK) == 0;
}

/* A key that stays in place is verified only when it appears. */
static bool find_key(struct guardian_monitor *monitor)
{
    const char *path = monitor->settings.key_file;
    struct stat info;

    if (path[0] == '\0' || lstat(path, &info) != 0
        || !device_exists(info.st_dev)) {
        return false;
    }
    if (monitor->key_present && info.st_dev == monitor->device) {
        return true;
    }
    monitor->device = info.st_dev;
    return guardian_token_verify(path, monitor->state_path)
        == GUARDIAN_TOKEN_ACCEPTED;
}

static void lock_screen(struct guardian_monitor *monitor)
{
    if (monitor->dry_run) {
        g_print("%s\n", _("The screen would have been locked now."));
        monitor->lock_attempts_left = 0;
        return;
    }
    if (guardian_screen_is_locked(monitor->all_sessions)) {
        g_print("%s\n", _("The screen is locked."));
        monitor->lock_attempts_left = 0;
        return;
    }
    guardian_screen_lock(monitor->all_sessions);
    if (--monitor->lock_attempts_left == 0) {
        g_printerr("%s\n", _("Could not confirm that the screen was locked."));
    }
}

void guardian_monitor_apply(struct guardian_monitor *monitor,
                            const struct guardian_settings *settings)
{
    const bool restart = settings->enabled != monitor->settings.enabled
        || strcmp(settings->key_file, monitor->settings.key_file) != 0;

    monitor->settings = *settings;
    if (restart) {
        guardian_key_watch_init(&monitor->watch, 0);
        monitor->key_present = false;
        monitor->lock_attempts_left = 0;
    }
    monitor->watch.grace_ms = (uint64_t)settings->grace_seconds * 1000U;
}

bool guardian_monitor_poll(struct guardian_monitor *monitor)
{
    const bool was_armed = monitor->watch.armed;
    const bool was_present = monitor->key_present;

    if (!monitor->settings.enabled) {
        return false;
    }
    monitor->key_present = find_key(monitor);
    if (monitor->key_present != was_present) {
        g_print("%s\n", monitor->key_present ? _("The key is present.")
                                             : _("The key is gone."));
    }
    if (guardian_key_watch_update(&monitor->watch, monitor->key_present,
                                  now_ms())) {
        monitor->lock_attempts_left = LOCK_ATTEMPTS;
    }
    if (monitor->lock_attempts_left > 0) {
        lock_screen(monitor);
    }
    return monitor->key_present != was_present
        || monitor->watch.armed != was_armed;
}
