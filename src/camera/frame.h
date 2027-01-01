/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_CAMERA_FRAME_H
#define GUARDIAN_CAMERA_FRAME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Enough to see what the camera sees, and little to transfer. */
#define GUARDIAN_FRAME_WIDTH 320U
#define GUARDIAN_FRAME_HEIGHT 180U
/* The largest picture that is accepted from a camera. */
#define GUARDIAN_FRAME_MAX_WIDTH 1920U
#define GUARDIAN_FRAME_MAX_HEIGHT 1440U

struct guardian_frame_size {
    uint32_t width;
    uint32_t height;
};

/* Whether a is a better choice than b: the smallest that is large enough, and
 * otherwise the largest. Sizes that cannot be used are never better. */
bool guardian_frame_size_is_better(struct guardian_frame_size a,
                                   struct guardian_frame_size b);

bool guardian_frame_size_is_valid(struct guardian_frame_size size);

/* Converts a picture in the format YUYV to 3 bytes per pixel. The data come from
 * the camera: returns false if there are fewer than the size calls for. The
 * result must have room for 3 * width * height bytes. */
bool guardian_frame_to_rgb(const uint8_t *data, size_t length, size_t stride,
                           struct guardian_frame_size size, uint8_t *rgb);

/* Whether a picture in the format YUYV is dark, and exactly the same all over. A
 * picture of a dark room has some noise, so this means that a shutter in front of
 * the lens is closed. Returns false if there are too few data. */
bool guardian_frame_is_blank(const uint8_t *data, size_t length, size_t stride,
                             struct guardian_frame_size size);

#endif
