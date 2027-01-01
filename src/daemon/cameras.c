/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "daemon/keys.h"
#include "daemon/peripherals.h"

#include <string.h>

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
        || !g_utf8_validate(node, -1, NULL) || guardian_peripheral_at(list, path) != NULL) {
        return;
    }
    struct guardian_peripheral *camera = g_new0(struct guardian_peripheral, 1);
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

void guardian_cameras_find(GPtrArray *list)
{
    guardian_peripherals_each("video4linux", add_usb_camera, list);
}
