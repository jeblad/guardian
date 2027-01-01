/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_DAEMON_CAMERAS_H
#define GUARDIAN_DAEMON_CAMERAS_H

#include <glib.h>
#include <stdbool.h>

/* A connected camera. The texts come from the device, and are cleaned for
 * display. */
struct guardian_camera {
    char *path;
    char *node; /* The video device to read pictures from. */
    char *device_id; /* Vendor, product and serial number. */
    char *label;
    char *detail;
};

struct guardian_cameras {
    /* For development and tests: every file in this directory counts as a
     * camera. It is named after the file, and identified by the contents. NULL
     * in normal use. */
    const char *simulated;
    GPtrArray *list; /* struct guardian_camera */
};

/* Lists the connected USB cameras, without opening any of them. Virtual cameras
 * are left out. Must be called regularly. Returns true if the list changed. */
bool guardian_cameras_update(struct guardian_cameras *cameras);
void guardian_cameras_free(struct guardian_cameras *cameras);

const struct guardian_camera *
guardian_cameras_find(const struct guardian_cameras *cameras, const char *path);

/* The camera with the given ID, or NULL if it is not connected. */
const struct guardian_camera *
guardian_cameras_find_device(const struct guardian_cameras *cameras,
                             const char *device_id);

#endif
