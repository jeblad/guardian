/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "app/preview.h"

#include <glib-unix.h>
#include <libintl.h>

#define _(text) gettext(text)

/* How long to wait before trying a camera that could not be used. */
#define RETRY_SECONDS 5U

struct opening {
    struct guardian_preview *preview;
    char *path;
    bool simulated;
    struct guardian_capture *capture;
};

static void update(struct guardian_preview *preview);

static void free_opening(gpointer data)
{
    struct opening *opening = data;

    g_clear_pointer(&opening->capture, guardian_capture_close);
    g_free(opening->path);
    g_free(opening);
}

static void stop(struct guardian_preview *preview)
{
    g_clear_handle_id(&preview->source, g_source_remove);
    g_clear_handle_id(&preview->retry, g_source_remove);
    g_clear_pointer(&preview->capture, guardian_capture_close);
    g_clear_pointer(&preview->open_path, g_free);
    if (preview->picture != NULL) {
        gtk_picture_set_paintable(preview->picture, NULL);
    }
}

static void note_closed(struct guardian_preview *preview, bool closed)
{
    if (preview->closed != closed) {
        preview->closed = closed;
        preview->changed(preview->data);
    }
}

static gboolean on_retry(gpointer data)
{
    struct guardian_preview *preview = data;

    preview->retry = 0;
    update(preview);
    return G_SOURCE_REMOVE;
}

/* Says what is wrong, and tries again later. */
static void fail(struct guardian_preview *preview, const char *text)
{
    stop(preview);
    note_closed(preview, false);
    gtk_label_set_text(preview->label, text);
    preview->retry = g_timeout_add_seconds(RETRY_SECONDS, on_retry, preview);
}

static gboolean on_picture(gint fd, GIOCondition condition, gpointer data)
{
    struct guardian_preview *preview = data;
    const struct guardian_frame_size size =
        guardian_capture_size(preview->capture);
    const gsize stride = (gsize)size.width * 3;
    guint8 *rgb = g_malloc(stride * size.height);

    (void)fd;
    (void)condition;
    const enum guardian_capture_picture result =
        guardian_capture_read(preview->capture, rgb);
    if (result == GUARDIAN_PICTURE_NEW) {
        GBytes *bytes = g_bytes_new_take(rgb, stride * size.height);
        GdkTexture *texture = gdk_memory_texture_new(
            (int)size.width, (int)size.height, GDK_MEMORY_R8G8B8, bytes, stride);
        /* The camera stays on, to see when the shutter is opened again. */
        const bool closed = guardian_capture_is_closed(preview->capture);
        gtk_picture_set_paintable(preview->picture,
                                  closed ? NULL : GDK_PAINTABLE(texture));
        gtk_label_set_text(preview->label,
                           closed ? _("The privacy shutter is closed.") : "");
        note_closed(preview, closed);
        g_object_unref(texture);
        g_bytes_unref(bytes);
        return G_SOURCE_CONTINUE;
    }
    g_free(rgb);
    if (result == GUARDIAN_PICTURE_LOST) {
        preview->source = 0; /* Removed by the return value. */
        fail(preview, _("There is no picture from the camera."));
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

static void open_camera(GTask *task, gpointer source, gpointer data,
                        GCancellable *cancellable)
{
    struct opening *opening = data;

    (void)source;
    (void)cancellable;
    g_task_return_int(task, (gssize)guardian_capture_open(
        opening->path, opening->simulated, &opening->capture));
}

/* The camera that should be on now, or NULL. */
static const char *wanted_path(const struct guardian_preview *preview)
{
    return preview->mapped && !gtk_window_is_suspended(preview->window)
        ? preview->path : NULL;
}

static void on_opened(GObject *source, GAsyncResult *result, gpointer data)
{
    struct guardian_preview *preview = data;
    struct opening *opening = g_task_get_task_data(G_TASK(result));
    const gssize outcome = g_task_propagate_int(G_TASK(result), NULL);

    (void)source;
    preview->opening = false;
    if (g_strcmp0(opening->path, wanted_path(preview)) != 0) {
        /* No longer wanted. It must be off before another one is opened. */
        g_clear_pointer(&opening->capture, guardian_capture_close);
        g_clear_pointer(&preview->open_path, g_free);
        update(preview);
        return;
    }
    if (outcome != GUARDIAN_CAPTURE_OPEN) {
        fail(preview, outcome == GUARDIAN_CAPTURE_BUSY
             ? _("Another program is using the camera.")
             : _("There is no picture from the camera."));
        return;
    }
    preview->capture = g_steal_pointer(&opening->capture);
    preview->source =
        g_unix_fd_add(guardian_capture_fd(preview->capture),
                      G_IO_IN | G_IO_ERR | G_IO_HUP, on_picture, preview);
}

/* Turns the camera on or off, depending on whether the picture can be seen. */
static void update(struct guardian_preview *preview)
{
    const char *wanted = wanted_path(preview);

    if (preview->opening || (wanted != NULL && preview->retry != 0)
        || g_strcmp0(wanted, preview->open_path) == 0) {
        if (wanted == NULL) {
            g_clear_handle_id(&preview->retry, g_source_remove);
        }
        return;
    }
    stop(preview);
    if (wanted == NULL) {
        return;
    }
    struct opening *opening = g_new0(struct opening, 1);
    opening->preview = preview;
    opening->path = g_strdup(wanted);
    opening->simulated = preview->simulated;
    if (gtk_label_get_text(preview->label)[0] == '\0') {
        gtk_label_set_text(preview->label, _("Starting the camera"));
    }
    preview->open_path = g_strdup(wanted);
    preview->opening = true;
    GTask *task = g_task_new(NULL, NULL, on_opened, preview);
    g_task_set_task_data(task, opening, free_opening);
    g_task_run_in_thread(task, open_camera);
    g_object_unref(task);
}

static void on_map(struct guardian_preview *preview)
{
    preview->mapped = true;
    update(preview);
}

static void on_unmap(struct guardian_preview *preview)
{
    preview->mapped = false;
    update(preview);
}

static void on_destroy(struct guardian_preview *preview)
{
    preview->mapped = false;
    preview->picture = NULL;
    stop(preview);
}

GtkWidget *guardian_preview_build(struct guardian_preview *preview,
                                  GtkWindow *window)
{
    GtkWidget *picture = gtk_picture_new();
    GtkWidget *label = gtk_label_new("");

    preview->window = window;
    preview->picture = GTK_PICTURE(picture);
    preview->label = GTK_LABEL(label);
    preview->widget = gtk_overlay_new();
    gtk_widget_set_size_request(preview->widget, (int)GUARDIAN_FRAME_WIDTH,
                                (int)GUARDIAN_FRAME_HEIGHT);
    gtk_widget_set_halign(preview->widget, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_bottom(preview->widget, 12);
    gtk_widget_set_overflow(preview->widget, GTK_OVERFLOW_HIDDEN);
    gtk_widget_add_css_class(preview->widget, "guardian-preview");
    gtk_widget_set_size_request(picture, (int)GUARDIAN_FRAME_WIDTH,
                                (int)GUARDIAN_FRAME_HEIGHT);
    gtk_label_set_wrap(preview->label, TRUE);
    gtk_label_set_justify(preview->label, GTK_JUSTIFY_CENTER);
    gtk_label_set_max_width_chars(preview->label, 30);
    gtk_overlay_set_child(GTK_OVERLAY(preview->widget), picture);
    gtk_overlay_add_overlay(GTK_OVERLAY(preview->widget), label);
    gtk_widget_set_visible(preview->widget, FALSE);
    g_signal_connect_swapped(preview->widget, "map", G_CALLBACK(on_map),
                             preview);
    g_signal_connect_swapped(preview->widget, "unmap", G_CALLBACK(on_unmap),
                             preview);
    g_signal_connect_swapped(preview->widget, "destroy", G_CALLBACK(on_destroy),
                             preview);
    /* The window is minimized, covered, or behind the lock screen. */
    g_signal_connect_swapped(window, "notify::suspended", G_CALLBACK(update),
                             preview);
    return preview->widget;
}

void guardian_preview_show(struct guardian_preview *preview, const char *path,
                           bool simulated, const char *name, const char *text)
{
    const bool changed = g_set_str(&preview->path, path);

    preview->simulated = simulated;
    if (changed) {
        g_clear_handle_id(&preview->retry, g_source_remove);
        note_closed(preview, false);
    }
    if (path == NULL || changed) {
        gtk_label_set_text(preview->label, text != NULL ? text : "");
    }
    gtk_widget_set_tooltip_text(GTK_WIDGET(preview->picture), name);
    gtk_picture_set_alternative_text(preview->picture, name);
    gtk_widget_set_visible(preview->widget, path != NULL || text != NULL);
    update(preview);
}
