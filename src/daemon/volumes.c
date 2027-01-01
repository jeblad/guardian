/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "daemon/volumes.h"

#include "daemon/keys.h"

#include <fcntl.h>
#include <gio/gio.h>
#include <libudev.h>
#include <mntent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/sysmacros.h>
#include <unistd.h>

#define MOUNT_TABLE "/proc/self/mounts"
#define EJECTED ".ejected"
#define BLOCK_DEVICES "/org/freedesktop/UDisks2/block_devices/"

static void free_volume(gpointer data)
{
    struct guardian_volume *volume = data;

    g_free(volume->path);
    g_free(volume->serial);
    g_free(volume->label);
    g_free(volume);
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

/* The kernel numbers the disks as they appear. Without the number, only the
 * device can be compared. */
static uint64_t device_sequence(dev_t device)
{
    static const char *const files[] = {"diskseq", "../diskseq"};
    uint64_t sequence = 0;

    /* A partition does not have a number of its own. */
    for (size_t i = 0; i < G_N_ELEMENTS(files) && sequence == 0; i++) {
        char *text = NULL;
        char *path = g_strdup_printf("/sys/dev/block/%u:%u/%s", major(device),
                                     minor(device), files[i]);
        if (g_file_get_contents(path, &text, NULL, NULL)) {
            sequence = g_ascii_strtoull(text, NULL, 10);
        }
        g_free(text);
        g_free(path);
    }
    return sequence;
}

bool guardian_device_is_attached(dev_t device, uint64_t sequence)
{
    return device_exists(device) && device_sequence(device) == sequence;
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
        volume->serial = guardian_clean_text(
            udev_device_get_property_value(device, "ID_SERIAL_SHORT"));
        volume->label = guardian_clean_text(label);
        volume->device = info.st_dev;
        volume->sequence = device_sequence(info.st_dev);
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
        char *ejected = g_build_filename(directory, entry, EJECTED, NULL);
        if (access(ejected, F_OK) != 0) {
            g_string_append_printf(names, "%s\n", entry);
        }
        g_free(ejected);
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
            volume->label = guardian_clean_text(*entry);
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

/* The name of a block device, such as "sdc1", or NULL. */
static char *device_name(dev_t device)
{
    char *path = g_strdup_printf("/sys/dev/block/%u:%u", major(device),
                                 minor(device));
    char *target = g_file_read_link(path, NULL);
    char *name = target != NULL ? g_path_get_basename(target) : NULL;

    /* Other characters are written differently in a D-Bus path. */
    for (const char *c = name; c != NULL && *c != '\0'; c++) {
        if (!g_ascii_isalnum(*c)) {
            g_clear_pointer(&name, g_free);
            break;
        }
    }
    g_free(target);
    g_free(path);
    return name;
}

static void eject_simulated(const struct guardian_volume *volume)
{
    char *path = g_build_filename(volume->path, EJECTED, NULL);
    const int fd = open(path, O_WRONLY | O_CREAT | O_CLOEXEC, 0600);

    if (fd >= 0) {
        close(fd);
    }
    g_free(path);
}

void guardian_volume_eject(const struct guardian_volumes *volumes,
                           const struct guardian_volume *volume)
{
    if (volumes->simulated != NULL) {
        eject_simulated(volume);
        return;
    }
    GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, NULL);
    char *name = device_name(volume->device);
    if (bus != NULL && name != NULL) {
        GVariantBuilder options;
        char *path = g_strconcat(BLOCK_DEVICES, name, NULL);
        g_variant_builder_init(&options, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&options, "{sv}", "auth.no_user_interaction",
                              g_variant_new_boolean(TRUE));
        g_dbus_connection_call(bus, "org.freedesktop.UDisks2", path,
                               "org.freedesktop.UDisks2.Filesystem", "Unmount",
                               g_variant_new("(a{sv})", &options), NULL,
                               G_DBUS_CALL_FLAGS_NONE, -1, NULL, NULL, NULL);
        g_free(path);
    }
    g_free(name);
    g_clear_object(&bus);
}

bool guardian_volume_has_room(const struct guardian_volume *volume,
                              uint64_t size)
{
    struct statvfs info;

    return volume->writable && statvfs(volume->path, &info) == 0
        && info.f_frsize > 0
        && (uint64_t)info.f_bavail > size / (uint64_t)info.f_frsize + 1U;
}
