/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "daemon/monitor.h"

#include "daemon/screen.h"
#include "token/token.h"

#include <glib.h>
#include <libintl.h>
#include <stdint.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define _(text) gettext(text)

/* How many polls to wait for the desktop to confirm the lock. There has to be
 * a limit: a desktop that never confirms would otherwise be locked over and
 * over again, and the user could not get in. */
#define LOCK_ATTEMPTS 20U

/* How many polls to try to eject a stick. It is often in use just after it has
 * been inserted, for example by the file manager. */
#define EJECT_ATTEMPTS 20U

/* Includes time spent suspended. */
static uint64_t now_ms(void)
{
    struct timespec now;

    if (clock_gettime(CLOCK_BOOTTIME, &now) != 0) {
        return 0;
    }
    return (uint64_t)now.tv_sec * 1000U + (uint64_t)now.tv_nsec / 1000000U;
}

/* Whether the stick of a key that has been checked is still in place. */
static bool is_attached(const struct guardian_key *key)
{
    if (key->device != 0) {
        return guardian_device_is_attached(key->device, key->sequence);
    }
    char *directory = g_path_get_dirname(key->path); /* Simulated. */
    const bool exists = g_file_test(directory, G_FILE_TEST_IS_DIR);
    g_free(directory);
    return exists;
}

/* A key that stays in place is verified only when it appears. */
static bool find_key(const struct guardian_monitor *monitor,
                     struct guardian_key *key)
{
    const GPtrArray *volumes = monitor->volumes.list;

    if (key->connected && key->held) {
        return is_attached(key);
    }
    char *name = guardian_key_file_name(key->id);
    char *state = guardian_keys_state_path(&monitor->memory_keys, key->id);
    bool found = false;

    for (guint i = 0; i < volumes->len && !found; i++) {
        const struct guardian_volume *volume = g_ptr_array_index(volumes, i);
        char *path = g_build_filename(volume->path, name, NULL);
        struct stat info;

        if (lstat(path, &info) == 0 && S_ISREG(info.st_mode)) {
            if (key->connected && g_strcmp0(path, key->path) == 0) {
                found = true;
            } else if (!key->refused) {
                const enum guardian_token_result result =
                    guardian_token_verify(path, state);
                found = result == GUARDIAN_TOKEN_ACCEPTED;
                if (found) {
                    key->device = volume->device;
                    key->sequence = volume->sequence;
                    key->ejects_left = key->only_key ? EJECT_ATTEMPTS : 0;
                }
                /* An error may be temporary, so try again next time. */
                key->refused = !found && result != GUARDIAN_TOKEN_ERROR;
            }
        }
        if (found) {
            g_set_str(&key->path, path);
        }
        g_free(path);
    }
    g_free(name);
    g_free(state);
    return found;
}

/* Returns true if the key was connected or removed. */
static bool set_connected(const struct guardian_keys *keys,
                          struct guardian_key *key, bool connected)
{
    if (connected == key->connected) {
        return false;
    }
    key->connected = connected;
    key->last_used = g_get_real_time() / G_USEC_PER_SEC;
    /* The time is only for display, so a failure is harmless. */
    (void)guardian_keys_save(keys, key);
    g_print(connected ? _("Connected: %s\n") : _("Removed: %s\n"), key->name);
    return true;
}

static bool note_connected(struct guardian_monitor *monitor,
                           const struct guardian_keys *keys,
                           struct guardian_key *key, bool connected)
{
    const bool changed = set_connected(keys, key, connected);

    monitor->key_inserted = monitor->key_inserted || (changed && connected);
    return changed;
}

/* Ejects the stick once each time it is inserted. If the user mounts it again
 * to get at the files, it is left alone. */
static void eject(const struct guardian_monitor *monitor,
                  struct guardian_key *key)
{
    char *directory = g_path_get_dirname(key->path);
    const struct guardian_volume *volume =
        guardian_volumes_find(&monitor->volumes, directory);

    g_free(directory);
    if (volume == NULL) {
        key->ejects_left = 0;
        return;
    }
    /* From now on, the file may be gone at any time. */
    key->held = true;
    guardian_volume_eject(&monitor->volumes, volume);
    if (--key->ejects_left == 0) {
        g_printerr(_("Could not eject %s. A program may be using it.\n"),
                   key->name);
    }
}

static bool update_memory_keys(struct guardian_monitor *monitor)
{
    const bool new_volumes = guardian_volumes_update(&monitor->volumes);
    const GPtrArray *keys = monitor->memory_keys.list;
    bool changed = new_volumes;

    for (guint i = 0; i < keys->len; i++) {
        struct guardian_key *key = g_ptr_array_index(keys, i);
        if (new_volumes) {
            key->refused = false;
        }
        changed = note_connected(monitor, &monitor->memory_keys, key,
                                 find_key(monitor, key)) || changed;
        if (!key->connected) {
            key->held = false;
            key->ejects_left = 0;
        } else if (key->ejects_left > 0) {
            eject(monitor, key);
        }
    }
    return changed;
}

static bool update_security_keys(struct guardian_monitor *monitor)
{
    const GPtrArray *keys = monitor->security_keys.list;
    bool changed =
        guardian_security_update(&monitor->devices, &monitor->security_keys);

    for (guint i = 0; i < keys->len; i++) {
        struct guardian_key *key = g_ptr_array_index(keys, i);
        changed = note_connected(
            monitor, &monitor->security_keys, key,
            guardian_security_is_connected(&monitor->devices, key->id))
            || changed;
    }
    return changed;
}

/* Peripherals are not keys, so this never counts as an inserted key. */
static bool update_allowlist(struct guardian_allowlist *list)
{
    bool changed = guardian_peripherals_update(&list->connected);

    for (guint i = 0; i < list->allowed.list->len; i++) {
        struct guardian_key *device = g_ptr_array_index(list->allowed.list, i);
        changed = set_connected(
            &list->allowed, device,
            guardian_peripherals_find_id(&list->connected, device->device_id)
                != NULL)
            || changed;
    }
    return changed;
}

static bool any_connected(const struct guardian_keys *keys)
{
    for (guint i = 0; i < keys->list->len; i++) {
        const struct guardian_key *key = g_ptr_array_index(keys->list, i);
        if (key->connected) {
            return true;
        }
    }
    return false;
}

bool guardian_monitor_has_key(const struct guardian_monitor *monitor)
{
    return any_connected(&monitor->memory_keys)
        || any_connected(&monitor->security_keys);
}

struct guardian_key *guardian_monitor_find_key(struct guardian_monitor *monitor,
                                               const char *id,
                                               struct guardian_keys **list)
{
    struct guardian_keys *keys = &monitor->memory_keys;
    struct guardian_key *key = guardian_keys_find(keys, id);

    if (key == NULL) {
        keys = &monitor->security_keys;
        key = guardian_keys_find(keys, id);
    }
    for (int i = 0; key == NULL && i < GUARDIAN_ALLOWLISTS; i++) {
        keys = &monitor->lists[i].allowed;
        key = guardian_keys_find(keys, id);
    }
    if (list != NULL) {
        *list = keys;
    }
    return key;
}

static void begin_lock(struct guardian_monitor *monitor)
{
    monitor->lock_attempts_left = LOCK_ATTEMPTS;
    monitor->lock_failed = false;
}

static void lock_screen(struct guardian_monitor *monitor)
{
    if (monitor->dry_run && !monitor->never_locks) {
        g_print("%s\n", _("The screen would have been locked now."));
        monitor->lock_attempts_left = 0;
        guardian_switch_lock_done(&monitor->change, true);
        return;
    }
    if (!monitor->dry_run
        && guardian_screen_is_locked(monitor->all_sessions)) {
        g_print("%s\n", _("The screen is locked."));
        monitor->lock_attempts_left = 0;
        guardian_switch_lock_done(&monitor->change, true);
        return;
    }
    if (!monitor->dry_run) {
        guardian_screen_lock(monitor->all_sessions);
    }
    if (--monitor->lock_attempts_left == 0) {
        monitor->lock_failed = true;
        g_printerr("%s\n", _("Could not confirm that the screen was locked."));
        guardian_switch_lock_done(&monitor->change, false);
    }
}

static void start_afresh(struct guardian_monitor *monitor)
{
    guardian_key_watch_init(&monitor->watch, monitor->watch.grace_ms);
    monitor->lock_attempts_left = 0;
}

void guardian_monitor_apply(struct guardian_monitor *monitor,
                            const struct guardian_settings *settings)
{
    monitor->settings = *settings;
    monitor->watch.grace_ms =
        (uint64_t)guardian_wait_seconds(&settings->hard_lock) * 1000U;
}

bool guardian_monitor_remove_key(struct guardian_monitor *monitor,
                                 const char *id)
{
    struct guardian_keys *keys = NULL;
    struct guardian_key *key = guardian_monitor_find_key(monitor, id, &keys);

    if (key == NULL) {
        return false;
    }
    /* Tidy up on the stick as well, if possible. There is nothing to tidy up on
     * a security key. */
    if (key->connected && key->path != NULL) {
        (void)unlink(key->path);
    }
    if (!guardian_keys_remove(keys, key)) {
        return false;
    }
    if (keys->kind == GUARDIAN_PERIPHERAL) {
        return true;
    }
    guardian_security_forget(&monitor->devices, id);
    if (!guardian_monitor_has_key(monitor)) {
        start_afresh(monitor);
    }
    return true;
}

struct guardian_switches
guardian_monitor_wanted(const struct guardian_monitor *monitor)
{
    return monitor->change.stage != GUARDIAN_SWITCH_IDLE
        ? monitor->change.wanted : monitor->settings.switches;
}

static void apply_switches(struct guardian_monitor *monitor)
{
    /* In a dry run, the screen counts as unlocked again at once. */
    if (monitor->change.stage != GUARDIAN_SWITCH_LOCKED
        || !guardian_switch_must_apply(
            &monitor->change,
            !monitor->dry_run
                && guardian_screen_is_locked(monitor->all_sessions))) {
        return;
    }
    if (monitor->settings.switches.enabled != monitor->change.wanted.enabled) {
        monitor->question = (struct guardian_question){0};
        start_afresh(monitor);
    }
    monitor->settings.switches = monitor->change.wanted;
    monitor->unsaved = true;
}

bool guardian_monitor_switch(struct guardian_monitor *monitor,
                             struct guardian_switches wanted)
{
    /* The screen may have been unlocked just now. A new change must then lock it
     * again, and not take effect together with the previous ones. */
    apply_switches(monitor);
    const struct guardian_switches before = guardian_monitor_wanted(monitor);
    if (wanted.enabled == before.enabled && wanted.camera == before.camera) {
        return false;
    }
    guardian_switch_request(&monitor->change, wanted, now_ms());
    return true;
}

/* Returns true if the user has left, or does not respond. */
static bool user_is_gone(struct guardian_monitor *monitor)
{
    if (!monitor->settings.switches.enabled) {
        return false;
    }
    if (guardian_key_watch_update(&monitor->watch,
                                  guardian_monitor_has_key(monitor),
                                  now_ms())) {
        /* There is nothing left to ask about. */
        monitor->question = (struct guardian_question){0};
        return true;
    }
    return guardian_question_expired(&monitor->question, now_ms());
}

bool guardian_monitor_ask(struct guardian_monitor *monitor)
{
    if (!monitor->settings.switches.enabled) {
        return false;
    }
    guardian_question_ask(
        &monitor->question,
        guardian_wait_seconds(&monitor->settings.answer)
            + GUARDIAN_DIMMING_SECONDS, now_ms());
    return true;
}

bool guardian_monitor_ask_idle(struct guardian_monitor *monitor)
{
    /* The key watch is armed while it waits for a key to come back. */
    if (guardian_monitor_has_key(monitor) || monitor->watch.armed
        || (!monitor->dry_run
            && guardian_screen_is_locked(monitor->all_sessions))) {
        return false;
    }
    return guardian_monitor_ask(monitor);
}

bool guardian_monitor_answer(struct guardian_monitor *monitor)
{
    return guardian_question_answer(&monitor->question, now_ms());
}

bool guardian_monitor_poll(struct guardian_monitor *monitor)
{
    const bool was_armed = monitor->watch.armed;
    const bool was_asking = monitor->question.open;
    const bool had_failed = monitor->lock_failed;
    const enum guardian_switch_stage stage = monitor->change.stage;
    const bool memory_changed = update_memory_keys(monitor);
    const bool security_changed = update_security_keys(monitor);
    bool changed = security_changed || memory_changed;

    for (int i = 0; i < GUARDIAN_ALLOWLISTS; i++) {
        changed = update_allowlist(&monitor->lists[i]) || changed;
    }

    /* Somebody has to be there to insert a key, just as to click on the
     * question. Neither of them tells who it is. */
    if (monitor->key_inserted) {
        monitor->key_inserted = false;
        (void)guardian_monitor_answer(monitor);
    }
    apply_switches(monitor);
    if (guardian_switch_must_lock(&monitor->change, now_ms())) {
        begin_lock(monitor);
    }
    if (user_is_gone(monitor)) {
        begin_lock(monitor);
    }
    if (monitor->lock_attempts_left > 0) {
        lock_screen(monitor);
    } else if (monitor->lock_failed && !monitor->dry_run
               && guardian_screen_is_locked(monitor->all_sessions)) {
        monitor->lock_failed = false; /* Somebody else locked it. */
    }
    return changed || monitor->watch.armed != was_armed
        || monitor->question.open != was_asking
        || monitor->lock_failed != had_failed
        || monitor->change.stage != stage;
}
