/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_APP_PREVIEW_H
#define GUARDIAN_APP_PREVIEW_H

#include "camera/capture.h"

#include <gtk/gtk.h>
#include <stdbool.h>

/* A small live picture from a camera. The camera is only on while the picture
 * can be seen. Nothing is stored. */
struct guardian_preview {
    GtkWindow *window;
    GtkWidget *widget;
    GtkPicture *picture;
    GtkLabel *label;    /* Says why there is no picture. */
    char *path;         /* The video device, or NULL for none. */
    bool simulated;
    bool mapped;
    bool opening;       /* In a thread. */
    char *open_path;    /* The device that is open, or being opened. */
    struct guardian_capture *capture;
    guint source;       /* Waits for pictures. */
    guint retry;
    bool closed;        /* The privacy shutter, when last seen. */
    void (*changed)(gpointer data); /* Called when closed has changed. */
    gpointer data;
};

GtkWidget *guardian_preview_build(struct guardian_preview *preview,
                                  GtkWindow *window);

/* Shows the picture from a video device. If the path is NULL, the text is shown
 * instead, or nothing at all if that is NULL as well. */
void guardian_preview_show(struct guardian_preview *preview, const char *path,
                           bool simulated, const char *name, const char *text);

#endif
