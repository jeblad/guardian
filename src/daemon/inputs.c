/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "daemon/keys.h"
#include "daemon/peripherals.h"

#include <linux/input.h>
#include <stdlib.h>
#include <string.h>

static bool has_property(struct udev_device *device, const char *name)
{
    return g_strcmp0(udev_device_get_property_value(device, name), "1") == 0;
}

/* A device that is a part of this one may already have told what it can be. */
static void add_role(struct guardian_peripheral *input, bool keyboard,
                     bool mouse)
{
    char *role = strrchr(input->device_id, ':');

    keyboard = keyboard || strcmp(role, GUARDIAN_IS_KEYBOARD) == 0
        || strcmp(role, GUARDIAN_IS_BOTH) == 0;
    mouse = mouse || strcmp(role, GUARDIAN_IS_MOUSE) == 0
        || strcmp(role, GUARDIAN_IS_BOTH) == 0;
    *role = '\0';
    char *id = g_strconcat(input->device_id,
                           keyboard && mouse ? GUARDIAN_IS_BOTH
                               : keyboard ? GUARDIAN_IS_KEYBOARD
                               : GUARDIAN_IS_MOUSE, NULL);
    g_free(input->device_id);
    input->device_id = id;
}

/* Adds a device that can be a keyboard, a mouse, or both. The ID tells it from
 * others of the same model, if possible. */
static void add_input(GPtrArray *list, const char *path, const char *name,
                      const char *model, const char *own, const char *connection,
                      bool keyboard, bool mouse)
{
    struct guardian_peripheral *input = guardian_peripheral_at(list, path);

    if (input == NULL) {
        char *clean_model = guardian_clean_text(model);
        char *clean_own = guardian_clean_text(own);
        input = g_new0(struct guardian_peripheral, 1);
        input->path = g_strdup(path);
        input->node = g_strdup("");
        input->device_id = g_strdup_printf("%s:%s:%s:", connection, clean_model,
                                           clean_own);
        input->label = guardian_clean_text(name);
        if (input->label[0] == '\0') {
            g_set_str(&input->label, clean_model);
        }
        input->detail = g_strdup_printf(
            "%s %s", connection, clean_own[0] != '\0' ? clean_own : clean_model);
        g_ptr_array_add(list, input);
        g_free(clean_own);
        g_free(clean_model);
    }
    add_role(input, keyboard, mouse);
}

static void add_usb(GPtrArray *list, struct udev_device *usb, bool keyboard,
                    bool mouse)
{
    const char *path = udev_device_get_syspath(usb);
    const char *vendor = udev_device_get_sysattr_value(usb, "idVendor");
    const char *product = udev_device_get_sysattr_value(usb, "idProduct");
    const char *maker = udev_device_get_sysattr_value(usb, "manufacturer");
    const char *name = udev_device_get_sysattr_value(usb, "product");

    if (path == NULL || vendor == NULL || product == NULL
        || !g_utf8_validate(path, -1, NULL)) {
        return;
    }
    char *model = g_strdup_printf("%s:%s", vendor, product);
    /* Many are only called something like "USB Receiver". */
    char *label = maker != NULL && name != NULL
        && !g_str_has_prefix(name, maker)
            ? g_strdup_printf("%s %s", maker, name) : g_strdup(name);
    add_input(list, path, label, model,
              udev_device_get_sysattr_value(usb, "serial"), "USB", keyboard,
              mouse);
    g_free(label);
    g_free(model);
}

static const char *connection_name(unsigned long bus)
{
    switch (bus) {
    case BUS_BLUETOOTH: return "Bluetooth";
    case BUS_I8042: return "PS/2";
    case BUS_I2C: return "I2C";
    case BUS_SPI: return "SPI";
    case BUS_RMI: return "RMI";
    default: return NULL;
    }
}

/* Built in, or connected by Bluetooth. */
static void add_other(GPtrArray *list, struct udev_device *device, bool keyboard,
                      bool mouse)
{
    const char *bus = udev_device_get_sysattr_value(device, "id/bustype");
    const char *vendor = udev_device_get_sysattr_value(device, "id/vendor");
    const char *product = udev_device_get_sysattr_value(device, "id/product");
    const char *name = udev_device_get_sysattr_value(device, "name");
    const char *address = udev_device_get_sysattr_value(device, "uniq");
    const char *path = udev_device_get_syspath(device);
    const char *connection =
        bus != NULL ? connection_name(strtoul(bus, NULL, 16)) : NULL;

    if (connection == NULL || vendor == NULL || product == NULL || path == NULL
        || !g_utf8_validate(path, -1, NULL)
        /* Bluetooth devices also look virtual, but have an address. */
        || (strstr(path, "/devices/virtual/") != NULL
            && (address == NULL || address[0] == '\0'))) {
        return;
    }
    char *model = g_strdup_printf("%s:%s", vendor, product);
    char *bluetooth = NULL;
    if (address != NULL && address[0] != '\0') {
        /* The parts of a Bluetooth device have only the address in common. */
        char *clean = guardian_clean_text(address);
        bluetooth = g_strdup_printf("bluetooth:%s", clean);
        g_free(clean);
    }
    add_input(list, bluetooth != NULL ? bluetooth : path, name, model,
              bluetooth != NULL ? address : name, connection, keyboard, mouse);
    g_free(bluetooth);
    g_free(model);
}

static void add_device(GPtrArray *list, struct udev_device *device)
{
    const bool keyboard = has_property(device, "ID_INPUT_KEYBOARD");
    const bool mouse = has_property(device, "ID_INPUT_MOUSE")
        || has_property(device, "ID_INPUT_TOUCHPAD")
        || has_property(device, "ID_INPUT_POINTINGSTICK");

    /* Each device is listed several times. Only the first has its details. */
    if ((!keyboard && !mouse)
        || udev_device_get_sysattr_value(device, "id/bustype") == NULL) {
        return;
    }
    struct udev_device *usb = udev_device_get_parent_with_subsystem_devtype(
        device, "usb", "usb_device"); /* Belongs to the device. */
    if (usb != NULL) {
        add_usb(list, usb, keyboard, mouse);
    } else {
        add_other(list, device, keyboard, mouse);
    }
}

void guardian_inputs_find(GPtrArray *list)
{
    guardian_peripherals_each("input", add_device, list);
}
