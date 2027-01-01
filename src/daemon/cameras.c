/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "daemon/cameras.h"

#include "daemon/keys.h"

#include <libudev.h>
#include <string.h>

static void free_camera(gpointer data)
{
    struct guardian_camera *camera = data;

    g_free(camera->path);
    g_free(camera->node);
    g_free(camera->device_id);
    g_free(camera->label);
    g_free(camera->detail);
    g_free(camera);
}

static bool has_path(const GPtrArray *list, const char *path)
{
    for (guint i = 0; i < list->len; i++) {
        const struct guardian_camera *camera = g_ptr_array_index(list, i);
        if (strcmp(camera->path, path) == 0) {
            return true;
        }
    }
    return false;
}

/* One camera often has several video devices. They are parts of the same USB
 * device, which therefore stands for the camera. A virtual camera has none. */
static void add_usb_camera(GPtrArray *list, struct udev_device *video)
{
    const char *capabilities =
        udev_device_get_property_value(video, "ID_V4L_CAPABILITIES");
    struct udev_device *usb = udev_device_get_parent_with_subsystem_devtype(
        video, "usb", "usb_device"); /* Belongs to the video device. */

    if (usb == NULL || capabilities == NULL
        || strstr(capabilities, ":capture:") == NULL) {
        return;
    }
    const char *path = udev_device_get_syspath(usb);
    const char *node = udev_device_get_devnode(video);
    const char *vendor = udev_device_get_sysattr_value(usb, "idVendor");
    const char *product = udev_device_get_sysattr_value(usb, "idProduct");
    if (path == NULL || node == NULL || vendor == NULL || product == NULL
        || !g_utf8_validate(path, -1, NULL)
        || !g_utf8_validate(node, -1, NULL) || has_path(list, path)) {
        return;
    }
    struct guardian_camera *camera = g_new0(struct guardian_camera, 1);
    char *model = g_strdup_printf("%s:%s", vendor, product);
    char *clean_model = guardian_clean_text(model);
    char *serial =
        guardian_clean_text(udev_device_get_sysattr_value(usb, "serial"));
    camera->path = g_strdup(path);
    camera->node = g_strdup(node);
    camera->device_id = g_strdup_printf("%s:%s", clean_model, serial);
    camera->label =
        guardian_clean_text(udev_device_get_sysattr_value(usb, "product"));
    if (camera->label[0] == '\0') {
        g_set_str(&camera->label, clean_model);
    }
    camera->detail = g_strdup(serial[0] != '\0' ? serial : clean_model);
    g_ptr_array_add(list, camera);
    g_free(serial);
    g_free(clean_model);
    g_free(model);
}

static void list_usb_cameras(GPtrArray *list)
{
    struct udev *udev = udev_new();
    struct udev_enumerate *search =
        udev != NULL ? udev_enumerate_new(udev) : NULL;
    struct udev_list_entry *entry;

    if (search != NULL
        && udev_enumerate_add_match_subsystem(search, "video4linux") >= 0
        && udev_enumerate_scan_devices(search) >= 0) {
        udev_list_entry_foreach(entry, udev_enumerate_get_list_entry(search)) {
            struct udev_device *video = udev_device_new_from_syspath(
                udev, udev_list_entry_get_name(entry));
            if (video != NULL) {
                add_usb_camera(list, video);
                udev_device_unref(video);
            }
        }
    }
    if (search != NULL) {
        udev_enumerate_unref(search);
    }
    if (udev != NULL) {
        udev_unref(udev);
    }
}

static void list_simulated(GPtrArray *list, const char *directory)
{
    GDir *entries = g_dir_open(directory, 0, NULL);
    const char *entry;

    while (entries != NULL && (entry = g_dir_read_name(entries)) != NULL) {
        char *path = g_build_filename(directory, entry, NULL);
        char *text = NULL;
        if (g_file_get_contents(path, &text, NULL, NULL)) {
            struct guardian_camera *camera = g_new0(struct guardian_camera, 1);
            camera->path = g_strdup(path);
            camera->node = g_strdup(path);
            camera->device_id = guardian_clean_text(text);
            camera->label = guardian_clean_text(entry);
            camera->detail = g_strdup(camera->device_id);
            g_ptr_array_add(list, camera);
        }
        g_free(text);
        g_free(path);
    }
    if (entries != NULL) {
        g_dir_close(entries);
    }
}

static int compare_paths(gconstpointer a, gconstpointer b)
{
    const struct guardian_camera *const *first = a;
    const struct guardian_camera *const *second = b;

    return strcmp((*first)->path, (*second)->path);
}

static bool is_same_list(const GPtrArray *a, const GPtrArray *b)
{
    if (a == NULL || a->len != b->len) {
        return false;
    }
    for (guint i = 0; i < a->len; i++) {
        const struct guardian_camera *first = g_ptr_array_index(a, i);
        const struct guardian_camera *second = g_ptr_array_index(b, i);
        if (strcmp(first->path, second->path) != 0
            || strcmp(first->node, second->node) != 0
            || strcmp(first->device_id, second->device_id) != 0
            || strcmp(first->label, second->label) != 0) {
            return false;
        }
    }
    return true;
}

bool guardian_cameras_update(struct guardian_cameras *cameras)
{
    GPtrArray *list = g_ptr_array_new_with_free_func(free_camera);

    if (cameras->simulated != NULL) {
        list_simulated(list, cameras->simulated);
    } else {
        list_usb_cameras(list);
    }
    g_ptr_array_sort(list, compare_paths);
    if (is_same_list(cameras->list, list)) {
        g_ptr_array_unref(list);
        return false;
    }
    g_clear_pointer(&cameras->list, g_ptr_array_unref);
    cameras->list = list;
    return true;
}

void guardian_cameras_free(struct guardian_cameras *cameras)
{
    g_clear_pointer(&cameras->list, g_ptr_array_unref);
}

const struct guardian_camera *
guardian_cameras_find(const struct guardian_cameras *cameras, const char *path)
{
    for (guint i = 0; cameras->list != NULL && i < cameras->list->len; i++) {
        const struct guardian_camera *camera =
            g_ptr_array_index(cameras->list, i);
        if (strcmp(camera->path, path) == 0) {
            return camera;
        }
    }
    return NULL;
}

const struct guardian_camera *
guardian_cameras_find_device(const struct guardian_cameras *cameras,
                             const char *device_id)
{
    for (guint i = 0; cameras->list != NULL && i < cameras->list->len; i++) {
        const struct guardian_camera *camera =
            g_ptr_array_index(cameras->list, i);
        if (strcmp(camera->device_id, device_id) == 0) {
            return camera;
        }
    }
    return NULL;
}
