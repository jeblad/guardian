/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

/* Pictures from a camera: the choice of size, and the conversion. */

#include "camera/capture.h"
#include "check.h"

#include <poll.h>
#include <string.h>

static void check_sizes(void)
{
    const struct guardian_frame_size none = {0, 0}, tiny = {160, 120},
        fits = {320, 180}, larger = {640, 480}, odd = {321, 200},
        huge = {3840, 2160};

    CHECK(guardian_frame_size_is_better(tiny, none));
    CHECK(!guardian_frame_size_is_better(none, tiny));
    CHECK(guardian_frame_size_is_better(fits, tiny));
    CHECK(guardian_frame_size_is_better(fits, larger));
    CHECK(!guardian_frame_size_is_better(larger, fits));
    CHECK(guardian_frame_size_is_better(larger, tiny));
    CHECK(!guardian_frame_size_is_better(odd, none));
    CHECK(!guardian_frame_size_is_better(huge, none));
}

static void check_conversion(void)
{
    /* Black and white, then two red pixels. The lines are padded. */
    const uint8_t data[] = {16, 128, 235, 128, 9, 9, 81, 90, 81, 240};
    const struct guardian_frame_size size = {2, 2};
    const uint8_t first[] = {0, 0, 0, 255, 255, 255};
    uint8_t rgb[12];

    CHECK(guardian_frame_to_rgb(data, sizeof data, 6, size, rgb));
    CHECK(memcmp(rgb, first, sizeof first) == 0);
    CHECK(rgb[6] > 250 && rgb[7] < 5 && rgb[8] < 5);

    /* Too little data, and lines that are shorter than the picture. */
    CHECK(!guardian_frame_to_rgb(data, sizeof data - 1, 6, size, rgb));
    CHECK(!guardian_frame_to_rgb(data, 0, 6, size, rgb));
    CHECK(!guardian_frame_to_rgb(data, sizeof data, 3, size, rgb));
    CHECK(!guardian_frame_to_rgb(data, sizeof data, 0, size, rgb));
}

static void check_capture(const char *path)
{
    static uint8_t rgb[GUARDIAN_FRAME_WIDTH * GUARDIAN_FRAME_HEIGHT * 3];
    struct guardian_capture *capture = NULL;

    /* An ordinary file is not a camera. */
    CHECK(guardian_capture_open(path, false, &capture)
          == GUARDIAN_CAPTURE_FAILED);
    CHECK(guardian_capture_open("/dev/null", false, &capture)
          == GUARDIAN_CAPTURE_FAILED);
    CHECK(capture == NULL);
    CHECK(guardian_capture_open(path, true, &capture) == GUARDIAN_CAPTURE_OPEN);
    CHECK(guardian_capture_read(capture, rgb) == GUARDIAN_PICTURE_NONE);
    struct pollfd wait = {.fd = guardian_capture_fd(capture), .events = POLLIN};
    CHECK(poll(&wait, 1, 2000) == 1);
    CHECK(guardian_capture_read(capture, rgb) == GUARDIAN_PICTURE_NEW);
    guardian_capture_close(capture);
}

int main(int argc, char **argv)
{
    (void)argc;
    check_sizes();
    check_conversion();
    check_capture(argv[0]);
    return 0;
}
