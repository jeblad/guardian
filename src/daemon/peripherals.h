/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_DAEMON_PERIPHERALS_H
#define GUARDIAN_DAEMON_PERIPHERALS_H

#include <glib.h>
#include <libudev.h>
#include <stdbool.h>
#include <time.h>

/* A connected device that the user can allow Guardian to use: a camera, or a
 * keyboard or mouse. The texts come from the device, and are cleaned for display. */
struct guardian_peripheral {
    char *path;
    char *node;      /* Cameras only: the video device to read pictures from. */
    char *device_id; /* Recognizes the device. All of it can be forged. */
    char *label;
    char *detail;
};

struct guardian_peripherals {
    /* Adds the connected devices to the list, without opening any of them. */
    void (*find)(GPtrArray *list);
    /* For development and tests: every file in this directory counts as a device.
     * It is named after the file, and recognized by the contents. NULL in normal
     * use. */
    const char *simulated;
    GPtrArray *list; /* struct guardian_peripheral */
    struct timespec searched; /* The last change in udev before the search. */
    unsigned skipped;         /* Updates without a search since then. */
};

/* Must be called regularly. Returns true if the list changed. */
bool guardian_peripherals_update(struct guardian_peripherals *peripherals);
void guardian_peripherals_free(struct guardian_peripherals *peripherals);

const struct guardian_peripheral *
guardian_peripherals_find(const struct guardian_peripherals *peripherals,
                          const char *path);
/* The device with the given ID, or NULL if it is not connected. */
const struct guardian_peripheral *
guardian_peripherals_find_id(const struct guardian_peripherals *peripherals,
                             const char *device_id);

/* For the functions that find devices: calls a function for each device of a
 * subsystem, and looks for a path in the list. */
void guardian_peripherals_each(const char *subsystem,
                               void (*add)(GPtrArray *list,
                                           struct udev_device *device),
                               GPtrArray *list);
struct guardian_peripheral *guardian_peripheral_at(const GPtrArray *list,
                                                   const char *path);

/* USB cameras. Virtual cameras are left out. */
void guardian_cameras_find(GPtrArray *list);

/* Keyboards and mice, including touchpads. Those that are parts of the same
 * device, such as a wireless receiver, are one. What a program has made is left
 * out. The ID ends with what the device can be, so a mouse that suddenly also is a
 * keyboard is not recognized. */
#define GUARDIAN_IS_KEYBOARD ":keyboard"
#define GUARDIAN_IS_MOUSE ":mouse"
#define GUARDIAN_IS_BOTH ":keyboard+mouse"
void guardian_inputs_find(GPtrArray *list);

#endif
