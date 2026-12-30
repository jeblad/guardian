/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_DAEMON_SECURITY_H
#define GUARDIAN_DAEMON_SECURITY_H

#include "daemon/keys.h"

#include <glib.h>
#include <stdbool.h>

/* Security keys (FIDO2). Guardian never resets or reconfigures them, and stores
 * nothing on them; see AGENTS.md. */

enum guardian_security_state {
    GUARDIAN_SECURITY_UNCHECKED = 0,
    GUARDIAN_SECURITY_BUSY,    /* A thread is talking to the device. */
    GUARDIAN_SECURITY_UNKNOWN, /* Not one of the registered keys. */
    GUARDIAN_SECURITY_KNOWN    /* Proved to be the key with key_id. */
};

struct guardian_security_device {
    char *path;
    char *instance; /* Differs each time a device is inserted. */
    char *label;
    char *detail;
    bool has_pin;
    enum guardian_security_state state;
    char key_id[GUARDIAN_KEY_ID_SIZE];
};

struct guardian_security_devices {
    /* For development and tests: every file in this directory counts as a
     * security key. NULL in normal use. */
    const char *simulated;
    char *seen;
    unsigned rescans_left;
    GPtrArray *list; /* struct guardian_security_device */
    bool changed; /* A device has got a new state since the last update. */
};

enum guardian_security_result {
    GUARDIAN_SECURITY_FAILED = 0,
    GUARDIAN_SECURITY_WRONG_PIN,
    GUARDIAN_SECURITY_REGISTERED
};

void guardian_security_init(void);

/* Must be called regularly. Finds the devices, and starts to check new ones
 * against the registered keys. The check runs in a thread, so that a device
 * that does not answer cannot stop the service. Returns true if the list of
 * devices has changed. */
bool guardian_security_update(struct guardian_security_devices *devices,
                              const struct guardian_keys *keys);
void guardian_security_free(struct guardian_security_devices *devices);

/* The key is no longer registered, so its device can be registered again. */
void guardian_security_forget(struct guardian_security_devices *devices,
                              const char *key_id);

struct guardian_security_device *
guardian_security_find(const struct guardian_security_devices *devices,
                       const char *path);
/* Whether a device that has proved to be the key is connected. */
bool guardian_security_is_connected(
    const struct guardian_security_devices *devices, const char *key_id);

/* Registers a device by filling in the credential and public key. The PIN is
 * optional, and NULL if it is not used. Waits for the user to touch the device,
 * so this must be called from a thread. */
enum guardian_security_result
guardian_security_register(const char *path, bool simulated, const char *pin,
                           struct guardian_key *key);

#endif
