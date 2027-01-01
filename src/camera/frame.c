/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "camera/frame.h"

#include <string.h>

/* Black is 16. */
#define DARK 32U

bool guardian_frame_size_is_valid(struct guardian_frame_size size)
{
    /* Two pixels share their color. */
    return size.width >= 2 && size.width % 2 == 0 && size.height >= 1
        && size.width <= GUARDIAN_FRAME_MAX_WIDTH
        && size.height <= GUARDIAN_FRAME_MAX_HEIGHT;
}

static bool is_large_enough(struct guardian_frame_size size)
{
    return size.width >= GUARDIAN_FRAME_WIDTH
        && size.height >= GUARDIAN_FRAME_HEIGHT;
}

bool guardian_frame_size_is_better(struct guardian_frame_size a,
                                   struct guardian_frame_size b)
{
    if (!guardian_frame_size_is_valid(a) || !guardian_frame_size_is_valid(b)) {
        return guardian_frame_size_is_valid(a);
    }
    if (is_large_enough(a) != is_large_enough(b)) {
        return is_large_enough(a);
    }
    const uint32_t area_a = a.width * a.height;
    const uint32_t area_b = b.width * b.height;
    return is_large_enough(a) ? area_a < area_b : area_a > area_b;
}

static uint8_t clamp(int value)
{
    if (value < 0) {
        return 0;
    }
    if (value > 255 * 256) {
        return UINT8_MAX;
    }
    return (uint8_t)(value / 256);
}

/* BT.601, with a limited range, in fixed point. */
static void put_pixel(uint8_t *rgb, int y, int u, int v)
{
    const int light = 298 * (y - 16) + 128;

    rgb[0] = clamp(light + 409 * (v - 128));
    rgb[1] = clamp(light - 100 * (u - 128) - 208 * (v - 128));
    rgb[2] = clamp(light + 516 * (u - 128));
}

static bool has_lines(size_t length, size_t stride,
                      struct guardian_frame_size size)
{
    const size_t line = (size_t)size.width * 2;

    return guardian_frame_size_is_valid(size) && stride >= line
        && length >= line && (length - line) / stride >= size.height - 1;
}

bool guardian_frame_is_blank(const uint8_t *data, size_t length, size_t stride,
                             struct guardian_frame_size size)
{
    if (!has_lines(length, stride, size) || data[0] > DARK
        || data[2] != data[0]) {
        return false;
    }
    for (size_t row = 0; row < size.height; row++) {
        const uint8_t *in = data + row * stride;
        for (size_t x = 0; x < size.width; x += 2) {
            if (memcmp(in + x * 2, data, 4) != 0) {
                return false;
            }
        }
    }
    return true;
}

bool guardian_frame_to_rgb(const uint8_t *data, size_t length, size_t stride,
                           struct guardian_frame_size size, uint8_t *rgb)
{
    if (!has_lines(length, stride, size)) {
        return false;
    }
    for (size_t row = 0; row < size.height; row++) {
        const uint8_t *in = data + row * stride;
        for (size_t x = 0; x < size.width; x += 2, in += 4, rgb += 6) {
            put_pixel(rgb, in[0], in[1], in[3]);
            put_pixel(rgb + 3, in[2], in[1], in[3]);
        }
    }
    return true;
}
