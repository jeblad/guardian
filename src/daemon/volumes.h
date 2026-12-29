/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_DAEMON_VOLUMES_H
#define GUARDIAN_DAEMON_VOLUMES_H

#include <glib.h>
#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>

/* A mounted file system on a USB device. The texts come from the device, and
 * are cleaned for display. */
struct guardian_volume {
    char *path;
    char *serial;
    char *label;
    dev_t device;
    bool writable;
};

struct guardian_volumes {
    /* For development and tests: every directory in this directory counts as a
     * memory stick. NULL in normal use. */
    const char *simulated;
    char *seen; /* The mount table when the list was made. */
    GPtrArray *list; /* struct guardian_volume */
};

/* Must be called regularly. Returns true if the list was made anew. */
bool guardian_volumes_update(struct guardian_volumes *volumes);
void guardian_volumes_free(struct guardian_volumes *volumes);

const struct guardian_volume *
guardian_volumes_find(const struct guardian_volumes *volumes, const char *path);

/* Whether a key file of the given size can be written to the volume. */
bool guardian_volume_has_room(const struct guardian_volume *volume,
                              uint64_t size);

#endif
