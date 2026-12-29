/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "daemon/volumes.h"

#include <libudev.h>
#include <mntent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/sysmacros.h>
#include <unistd.h>

#define MOUNT_TABLE "/proc/self/mounts"
#define MAX_TEXT 64U

static void free_volume(gpointer data)
{
    struct guardian_volume *volume = data;

    g_free(volume->path);
    g_free(volume->serial);
    g_free(volume->label);
    g_free(volume);
}

/* Device texts are untrusted: valid UTF-8, no control characters, limited
 * length. udev writes spaces as underscores. */
static char *clean_text(const char *text)
{
    GString *clean = g_string_new(NULL);
    char *valid = g_utf8_make_valid(text != NULL ? text : "", -1);

    for (const char *c = valid; *c != '\0'; c = g_utf8_next_char(c)) {
        const gunichar character = g_utf8_get_char(c);
        if (clean->len + 6 > MAX_TEXT) {
            break;
        }
        if (character == '_') {
            g_string_append_c(clean, ' ');
        } else if (!g_unichar_iscntrl(character)) {
            g_string_append_unichar(clean, character);
        }
    }
    g_free(valid);
    return g_strstrip(g_string_free(clean, FALSE));
}

/* A device that has been pulled out is gone from sysfs at once, while the file
 * system may stay mounted, and answer from the cache, for a while longer. */
static bool device_exists(dev_t device)
{
    char path[64];

    g_snprintf(path, sizeof path, "/sys/dev/block/%u:%u", major(device),
               minor(device));
    return access(path, F_OK) == 0;
}

static void add_usb_volume(GPtrArray *list, struct udev *udev,
                           const struct mntent *mount)
{
    struct stat info;

    if (!g_str_has_prefix(mount->mnt_fsname, "/dev/")
        || stat(mount->mnt_dir, &info) != 0 || major(info.st_dev) == 0
        || !g_utf8_validate(mount->mnt_dir, -1, NULL)) {
        return;
    }
    struct udev_device *device =
        udev_device_new_from_devnum(udev, 'b', info.st_dev);
    if (device == NULL) {
        return;
    }
    if (g_strcmp0(udev_device_get_property_value(device, "ID_BUS"), "usb")
        == 0) {
        struct guardian_volume *volume = g_new0(struct guardian_volume, 1);
        const char *label =
            udev_device_get_property_value(device, "ID_FS_LABEL");
        if (label == NULL) {
            label = udev_device_get_property_value(device, "ID_MODEL");
        }
        volume->path = g_strdup(mount->mnt_dir);
        volume->serial = clean_text(
            udev_device_get_property_value(device, "ID_SERIAL_SHORT"));
        volume->label = clean_text(label);
        volume->device = info.st_dev;
        volume->writable = hasmntopt(mount, MNTOPT_RO) == NULL;
        g_ptr_array_add(list, volume);
    }
    udev_device_unref(device);
}

static void list_usb_volumes(GPtrArray *list)
{
    struct udev *udev = udev_new();
    FILE *table = setmntent(MOUNT_TABLE, "re");
    struct mntent mount;
    char buffer[8192];

    if (udev != NULL && table != NULL) {
        while (getmntent_r(table, &mount, buffer, sizeof buffer) != NULL) {
            add_usb_volume(list, udev, &mount);
        }
    }
    if (table != NULL) {
        endmntent(table);
    }
    if (udev != NULL) {
        udev_unref(udev);
    }
}

static char *read_simulated(const char *directory)
{
    GString *names = g_string_new(NULL);
    GDir *entries = g_dir_open(directory, 0, NULL);
    const char *entry;

    while (entries != NULL && (entry = g_dir_read_name(entries)) != NULL) {
        g_string_append_printf(names, "%s\n", entry);
    }
    g_clear_pointer(&entries, g_dir_close);
    return g_string_free(names, FALSE);
}

static void list_simulated(GPtrArray *list, const char *directory,
                           const char *names)
{
    char **entries = g_strsplit(names, "\n", -1);

    for (char **entry = entries; *entry != NULL; entry++) {
        if (**entry != '\0') {
            struct guardian_volume *volume = g_new0(struct guardian_volume, 1);
            volume->path = g_build_filename(directory, *entry, NULL);
            volume->serial = g_strdup_printf("SIM-%s", *entry);
            volume->label = clean_text(*entry);
            volume->writable = true;
            g_ptr_array_add(list, volume);
        }
    }
    g_strfreev(entries);
}

static bool all_devices_exist(const GPtrArray *list)
{
    for (guint i = 0; i < list->len; i++) {
        const struct guardian_volume *volume = g_ptr_array_index(list, i);
        if (volume->device != 0 && !device_exists(volume->device)) {
            return false;
        }
    }
    return true;
}

bool guardian_volumes_update(struct guardian_volumes *volumes)
{
    char *now = NULL;

    if (volumes->simulated != NULL) {
        now = read_simulated(volumes->simulated);
    } else if (!g_file_get_contents(MOUNT_TABLE, &now, NULL, NULL)) {
        now = g_strdup(""); /* Nothing is mounted, as far as we know. */
    }
    if (volumes->list != NULL && g_strcmp0(now, volumes->seen) == 0
        && all_devices_exist(volumes->list)) {
        g_free(now);
        return false;
    }

    g_clear_pointer(&volumes->list, g_ptr_array_unref);
    volumes->list = g_ptr_array_new_with_free_func(free_volume);
    if (volumes->simulated != NULL) {
        list_simulated(volumes->list, volumes->simulated, now);
    } else {
        list_usb_volumes(volumes->list);
    }
    for (guint i = volumes->list->len; i > 0; i--) {
        const struct guardian_volume *volume =
            g_ptr_array_index(volumes->list, i - 1);
        if (volume->device != 0 && !device_exists(volume->device)) {
            g_ptr_array_remove_index(volumes->list, i - 1);
        }
    }
    g_free(volumes->seen);
    volumes->seen = now;
    return true;
}

void guardian_volumes_free(struct guardian_volumes *volumes)
{
    g_clear_pointer(&volumes->list, g_ptr_array_unref);
    g_clear_pointer(&volumes->seen, g_free);
}

const struct guardian_volume *
guardian_volumes_find(const struct guardian_volumes *volumes, const char *path)
{
    for (guint i = 0; i < volumes->list->len; i++) {
        const struct guardian_volume *volume =
            g_ptr_array_index(volumes->list, i);
        if (strcmp(volume->path, path) == 0) {
            return volume;
        }
    }
    return NULL;
}

bool guardian_volume_has_room(const struct guardian_volume *volume,
                              uint64_t size)
{
    struct statvfs info;

    return volume->writable && statvfs(volume->path, &info) == 0
        && info.f_frsize > 0
        && (uint64_t)info.f_bavail > size / (uint64_t)info.f_frsize + 1U;
}
