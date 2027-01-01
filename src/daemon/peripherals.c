/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "daemon/peripherals.h"

#include "daemon/keys.h"

#include <string.h>
#include <sys/stat.h>

/* Changes whenever udev has handled a device. The service has no access to the
 * network, and can therefore not get the events from udev itself. */
#define UDEV_DATA "/run/udev/data"
/* Search now and then in any case, in case a change was missed. */
#define MAX_SKIPPED 20U

static void free_peripheral(gpointer data)
{
    struct guardian_peripheral *peripheral = data;

    g_free(peripheral->path);
    g_free(peripheral->node);
    g_free(peripheral->device_id);
    g_free(peripheral->label);
    g_free(peripheral->detail);
    g_free(peripheral);
}

struct guardian_peripheral *guardian_peripheral_at(const GPtrArray *list,
                                                   const char *path)
{
    for (guint i = 0; list != NULL && i < list->len; i++) {
        struct guardian_peripheral *peripheral = g_ptr_array_index(list, i);
        if (strcmp(peripheral->path, path) == 0) {
            return peripheral;
        }
    }
    return NULL;
}

void guardian_peripherals_each(const char *subsystem,
                               void (*add)(GPtrArray *list,
                                           struct udev_device *device),
                               GPtrArray *list)
{
    struct udev *udev = udev_new();
    struct udev_enumerate *search =
        udev != NULL ? udev_enumerate_new(udev) : NULL;
    struct udev_list_entry *entry;

    if (search != NULL
        && udev_enumerate_add_match_subsystem(search, subsystem) >= 0
        && udev_enumerate_scan_devices(search) >= 0) {
        udev_list_entry_foreach(entry, udev_enumerate_get_list_entry(search)) {
            struct udev_device *device = udev_device_new_from_syspath(
                udev, udev_list_entry_get_name(entry));
            if (device != NULL) {
                add(list, device);
                udev_device_unref(device);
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
            struct guardian_peripheral *peripheral =
                g_new0(struct guardian_peripheral, 1);
            peripheral->path = g_strdup(path);
            peripheral->node = g_strdup(path);
            peripheral->device_id = guardian_clean_text(text);
            peripheral->label = guardian_clean_text(entry);
            peripheral->detail = g_strdup(peripheral->device_id);
            g_ptr_array_add(list, peripheral);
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
    const struct guardian_peripheral *const *first = a;
    const struct guardian_peripheral *const *second = b;

    return strcmp((*first)->path, (*second)->path);
}

static bool is_same_list(const GPtrArray *a, const GPtrArray *b)
{
    if (a == NULL || a->len != b->len) {
        return false;
    }
    for (guint i = 0; i < a->len; i++) {
        const struct guardian_peripheral *first = g_ptr_array_index(a, i);
        const struct guardian_peripheral *second = g_ptr_array_index(b, i);
        if (strcmp(first->path, second->path) != 0
            || strcmp(first->node, second->node) != 0
            || strcmp(first->device_id, second->device_id) != 0
            || strcmp(first->label, second->label) != 0) {
            return false;
        }
    }
    return true;
}

/* A search reads many small files, so it is only done when it can find something
 * new. */
static bool needs_search(struct guardian_peripherals *peripherals)
{
    struct stat data;

    if (stat(UDEV_DATA, &data) != 0) {
        return true;
    }
    if (peripherals->list != NULL && peripherals->skipped < MAX_SKIPPED
        && data.st_mtim.tv_sec == peripherals->searched.tv_sec
        && data.st_mtim.tv_nsec == peripherals->searched.tv_nsec) {
        peripherals->skipped++;
        return false;
    }
    peripherals->searched = data.st_mtim;
    peripherals->skipped = 0;
    return true;
}

bool guardian_peripherals_update(struct guardian_peripherals *peripherals)
{
    if (peripherals->simulated == NULL && !needs_search(peripherals)) {
        return false;
    }
    GPtrArray *list = g_ptr_array_new_with_free_func(free_peripheral);

    if (peripherals->simulated != NULL) {
        list_simulated(list, peripherals->simulated);
    } else {
        peripherals->find(list);
    }
    g_ptr_array_sort(list, compare_paths);
    if (is_same_list(peripherals->list, list)) {
        g_ptr_array_unref(list);
        return false;
    }
    g_clear_pointer(&peripherals->list, g_ptr_array_unref);
    peripherals->list = list;
    return true;
}

void guardian_peripherals_free(struct guardian_peripherals *peripherals)
{
    g_clear_pointer(&peripherals->list, g_ptr_array_unref);
}

const struct guardian_peripheral *
guardian_peripherals_find(const struct guardian_peripherals *peripherals,
                          const char *path)
{
    return guardian_peripheral_at(peripherals->list, path);
}

const struct guardian_peripheral *
guardian_peripherals_find_id(const struct guardian_peripherals *peripherals,
                             const char *device_id)
{
    const GPtrArray *list = peripherals->list;

    for (guint i = 0; list != NULL && i < list->len; i++) {
        const struct guardian_peripheral *peripheral =
            g_ptr_array_index(list, i);
        if (strcmp(peripheral->device_id, device_id) == 0) {
            return peripheral;
        }
    }
    return NULL;
}
