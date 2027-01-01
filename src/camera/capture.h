/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_CAMERA_CAPTURE_H
#define GUARDIAN_CAMERA_CAPTURE_H

#include "camera/frame.h"

#include <stdbool.h>
#include <stdint.h>

/* Reads pictures from a camera, small and seldom, to save power. Runs without
 * privileges. The camera is on, and its light too, from open to close. */
struct guardian_capture;

enum guardian_capture_result {
    GUARDIAN_CAPTURE_FAILED,
    GUARDIAN_CAPTURE_BUSY, /* Another program is using the camera. */
    GUARDIAN_CAPTURE_OPEN
};

enum guardian_capture_picture {
    GUARDIAN_PICTURE_LOST, /* The camera is gone. */
    GUARDIAN_PICTURE_NONE, /* Nothing new, or a damaged picture. */
    GUARDIAN_PICTURE_NEW
};

/* May take a second. If simulated is set, the path is an ordinary file, and the
 * pictures are a pattern that moves. The shutter is closed if it is executable. Otherwise, it must be a video device. */
enum guardian_capture_result
guardian_capture_open(const char *path, bool simulated,
                      struct guardian_capture **capture);
void guardian_capture_close(struct guardian_capture *capture);

/* Can be read from when there may be a new picture. */
int guardian_capture_fd(const struct guardian_capture *capture);
struct guardian_frame_size
guardian_capture_size(const struct guardian_capture *capture);

/* The result must have room for 3 * width * height bytes. */
enum guardian_capture_picture
guardian_capture_read(struct guardian_capture *capture, uint8_t *rgb);

/* Whether the privacy shutter was closed in the last pictures. Some cameras tell,
 * and others send pictures that are completely black. */
bool guardian_capture_is_closed(const struct guardian_capture *capture);

#endif
