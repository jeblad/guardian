/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "camera/capture.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/timerfd.h>
#include <unistd.h>

#define BUFFERS 3U
#define PICTURES_PER_SECOND 5U
/* A limit for how many sizes and speeds a camera can list. */
#define MAX_CHOICES 256U
#define VIDEO_MAJOR 81U
/* A camera may send some black pictures when it starts. */
#define BLANK_PICTURES 5U

struct guardian_capture {
    int fd;
    bool simulated;
    unsigned step; /* Simulated only. */
    bool closed;   /* Simulated only. */
    struct guardian_frame_size size;
    size_t stride;
    bool has_shutter; /* The camera can tell whether it is closed. */
    unsigned blank;   /* The number of black pictures in a row. */
    unsigned count;
    struct {
        void *data;
        size_t length;
    } buffers[BUFFERS];
};

static int control(int fd, unsigned long request, void *argument)
{
    int result;

    do {
        result = ioctl(fd, request, argument);
    } while (result < 0 && errno == EINTR);
    return result;
}

static bool can_capture(int fd)
{
    struct v4l2_capability capability = {0};
    const __u32 needed = V4L2_CAP_VIDEO_CAPTURE | V4L2_CAP_STREAMING;
    struct stat info;

    return fstat(fd, &info) == 0 && S_ISCHR(info.st_mode)
        && major(info.st_rdev) == VIDEO_MAJOR
        && control(fd, VIDIOC_QUERYCAP, &capability) == 0
        && (capability.capabilities & V4L2_CAP_DEVICE_CAPS) != 0
        && (capability.device_caps & needed) == needed;
}

static struct guardian_frame_size choose_size(int fd)
{
    struct guardian_frame_size best = {0, 0};

    for (__u32 i = 0; i < MAX_CHOICES; i++) {
        struct v4l2_frmsizeenum choice = {
            .index = i, .pixel_format = V4L2_PIX_FMT_YUYV
        };
        if (control(fd, VIDIOC_ENUM_FRAMESIZES, &choice) != 0
            || choice.type != V4L2_FRMSIZE_TYPE_DISCRETE) {
            break;
        }
        const struct guardian_frame_size size = {choice.discrete.width,
                                                 choice.discrete.height};
        if (guardian_frame_size_is_better(size, best)) {
            best = size;
        }
    }
    if (best.width == 0) {
        /* The camera has no list. It picks the closest one it can. */
        best = (struct guardian_frame_size){GUARDIAN_FRAME_WIDTH,
                                            GUARDIAN_FRAME_HEIGHT};
    }
    return best;
}

static bool set_format(struct guardian_capture *capture)
{
    const struct guardian_frame_size wanted = choose_size(capture->fd);
    struct v4l2_format format = {.type = V4L2_BUF_TYPE_VIDEO_CAPTURE};
    struct v4l2_pix_format *picture = &format.fmt.pix;

    picture->width = wanted.width;
    picture->height = wanted.height;
    picture->pixelformat = V4L2_PIX_FMT_YUYV;
    picture->field = V4L2_FIELD_ANY;
    if (control(capture->fd, VIDIOC_S_FMT, &format) != 0) {
        return false;
    }
    capture->size =
        (struct guardian_frame_size){picture->width, picture->height};
    capture->stride = picture->bytesperline;
    return picture->pixelformat == V4L2_PIX_FMT_YUYV
        && guardian_frame_size_is_valid(capture->size);
}

/* Picks the slowest speed that is not below the wanted one. A camera that does
 * not support this runs at the speed it has. */
static void set_speed(const struct guardian_capture *capture)
{
    struct v4l2_fract best = {0, 0};

    for (__u32 i = 0; i < MAX_CHOICES; i++) {
        struct v4l2_frmivalenum choice = {
            .index = i,
            .pixel_format = V4L2_PIX_FMT_YUYV,
            .width = capture->size.width,
            .height = capture->size.height
        };
        if (control(capture->fd, VIDIOC_ENUM_FRAMEINTERVALS, &choice) != 0
            || choice.type != V4L2_FRMIVAL_TYPE_DISCRETE) {
            break;
        }
        const struct v4l2_fract time = choice.discrete;
        const bool usable = time.numerator > 0 && time.denominator > 0
            && (uint64_t)time.numerator * PICTURES_PER_SECOND
                <= time.denominator;
        if (usable
            && (best.denominator == 0
                || (uint64_t)time.numerator * best.denominator
                    > (uint64_t)best.numerator * time.denominator)) {
            best = time;
        }
    }
    if (best.denominator != 0) {
        struct v4l2_streamparm parameters = {
            .type = V4L2_BUF_TYPE_VIDEO_CAPTURE
        };
        parameters.parm.capture.timeperframe = best;
        (void)control(capture->fd, VIDIOC_S_PARM, &parameters);
    }
}

static bool map_buffers(struct guardian_capture *capture)
{
    struct v4l2_requestbuffers request = {
        .count = BUFFERS,
        .type = V4L2_BUF_TYPE_VIDEO_CAPTURE,
        .memory = V4L2_MEMORY_MMAP
    };

    if (control(capture->fd, VIDIOC_REQBUFS, &request) != 0) {
        return false;
    }
    for (__u32 i = 0; i < request.count && i < BUFFERS; i++) {
        struct v4l2_buffer buffer = {
            .index = i,
            .type = V4L2_BUF_TYPE_VIDEO_CAPTURE,
            .memory = V4L2_MEMORY_MMAP
        };
        if (control(capture->fd, VIDIOC_QUERYBUF, &buffer) != 0) {
            return false;
        }
        void *data = mmap(NULL, buffer.length, PROT_READ, MAP_SHARED,
                          capture->fd, (off_t)buffer.m.offset);
        if (data == MAP_FAILED) {
            return false;
        }
        capture->buffers[i].data = data;
        capture->buffers[i].length = buffer.length;
        capture->count++;
        if (control(capture->fd, VIDIOC_QBUF, &buffer) != 0) {
            return false;
        }
    }
    return capture->count > 0;
}

static bool is_shutter_closed(const struct guardian_capture *capture,
                              bool *known)
{
    struct v4l2_control shutter = {.id = V4L2_CID_PRIVACY};

    *known = control(capture->fd, VIDIOC_G_CTRL, &shutter) == 0;
    return *known && shutter.value != 0;
}

static bool start_camera(struct guardian_capture *capture)
{
    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;

    if (!can_capture(capture->fd) || !set_format(capture)) {
        return false;
    }
    set_speed(capture);
    (void)is_shutter_closed(capture, &capture->has_shutter);
    return map_buffers(capture)
        && control(capture->fd, VIDIOC_STREAMON, &type) == 0;
}

static bool start_pattern(struct guardian_capture *capture)
{
    const struct timespec period = {
        .tv_nsec = 1000000000L / (long)PICTURES_PER_SECOND
    };
    const struct itimerspec timer = {.it_interval = period, .it_value = period};

    capture->size = (struct guardian_frame_size){GUARDIAN_FRAME_WIDTH,
                                                 GUARDIAN_FRAME_HEIGHT};
    return timerfd_settime(capture->fd, 0, &timer, NULL) == 0;
}

enum guardian_capture_result
guardian_capture_open(const char *path, bool simulated,
                      struct guardian_capture **capture)
{
    struct guardian_capture *new = calloc(1, sizeof *new);

    *capture = NULL;
    if (new == NULL) {
        return GUARDIAN_CAPTURE_FAILED;
    }
    new->simulated = simulated;
    new->closed = simulated && access(path, X_OK) == 0;
    new->fd = !simulated
        ? open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC | O_NOCTTY)
        : access(path, R_OK) == 0
            ? timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC) : -1;
    errno = new->fd < 0 ? errno : 0;
    if (new->fd >= 0
        && (simulated ? start_pattern(new) : start_camera(new))) {
        *capture = new;
        return GUARDIAN_CAPTURE_OPEN;
    }
    const bool busy = errno == EBUSY;
    guardian_capture_close(new);
    return busy ? GUARDIAN_CAPTURE_BUSY : GUARDIAN_CAPTURE_FAILED;
}

void guardian_capture_close(struct guardian_capture *capture)
{
    for (unsigned i = 0; i < capture->count; i++) {
        (void)munmap(capture->buffers[i].data, capture->buffers[i].length);
    }
    if (capture->fd >= 0) {
        (void)close(capture->fd); /* Also turns the camera off. */
    }
    free(capture);
}

int guardian_capture_fd(const struct guardian_capture *capture)
{
    return capture->fd;
}

struct guardian_frame_size
guardian_capture_size(const struct guardian_capture *capture)
{
    return capture->size;
}

static void note_shutter(struct guardian_capture *capture, bool closed)
{
    if (!closed) {
        capture->blank = 0;
    } else if (capture->blank < BLANK_PICTURES) {
        capture->blank++;
    }
}

bool guardian_capture_is_closed(const struct guardian_capture *capture)
{
    return capture->blank == BLANK_PICTURES;
}

static enum guardian_capture_picture read_camera(
    struct guardian_capture *capture, uint8_t *rgb)
{
    struct v4l2_buffer buffer = {
        .type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP
    };

    if (control(capture->fd, VIDIOC_DQBUF, &buffer) != 0) {
        return errno == EAGAIN ? GUARDIAN_PICTURE_NONE : GUARDIAN_PICTURE_LOST;
    }
    if (buffer.index >= capture->count) {
        return GUARDIAN_PICTURE_LOST;
    }
    const size_t room = capture->buffers[buffer.index].length;
    const size_t length = buffer.bytesused < room ? buffer.bytesused : room;
    const bool ok = (buffer.flags & V4L2_BUF_FLAG_ERROR) == 0
        && guardian_frame_to_rgb(capture->buffers[buffer.index].data, length,
                                 capture->stride, capture->size, rgb);
    if (ok) {
        bool known = false;
        note_shutter(capture,
                     (capture->has_shutter && is_shutter_closed(capture, &known))
                         || guardian_frame_is_blank(
                             capture->buffers[buffer.index].data, length,
                             capture->stride, capture->size));
    }
    if (control(capture->fd, VIDIOC_QBUF, &buffer) != 0) {
        return GUARDIAN_PICTURE_LOST;
    }
    return ok ? GUARDIAN_PICTURE_NEW : GUARDIAN_PICTURE_NONE;
}

static enum guardian_capture_picture read_pattern(
    struct guardian_capture *capture, uint8_t *rgb)
{
    uint64_t ticks = 0;

    if (read(capture->fd, &ticks, sizeof ticks) != (ssize_t)sizeof ticks) {
        return errno == EAGAIN ? GUARDIAN_PICTURE_NONE : GUARDIAN_PICTURE_LOST;
    }
    capture->step += 8;
    note_shutter(capture, capture->closed);
    for (unsigned y = 0; y < capture->size.height; y++) {
        for (unsigned x = 0; x < capture->size.width; x++, rgb += 3) {
            rgb[0] = (uint8_t)(x + capture->step);
            rgb[1] = (uint8_t)y;
            rgb[2] = 128;
        }
    }
    return GUARDIAN_PICTURE_NEW;
}

enum guardian_capture_picture
guardian_capture_read(struct guardian_capture *capture, uint8_t *rgb)
{
    return capture->simulated ? read_pattern(capture, rgb)
                              : read_camera(capture, rgb);
}
