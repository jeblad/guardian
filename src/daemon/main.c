/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

/* The Guardian service. It watches the key, locks the screen, and is the only
 * program that reads and writes the settings. */

#include "bus/names.h"
#include "core/process.h"
#include "daemon/monitor.h"
#include "daemon/recovery.h"
#include "daemon/settings.h"
#include "token/token.h"

#include <errno.h>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <libintl.h>
#include <locale.h>
#include <polkit/polkit.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define _(text) gettext(text)
#define N_(text) (text)

#define POLL_INTERVAL_MS 500U
#define DEFAULT_STATE_DIR "/var/lib/guardian"

/* How long the service must have run before a stop locks the screen again. */
#define STABLE_US (60 * G_USEC_PER_SEC)

/* The size of the key file on a memory stick: 16 MiB. */
#define KEY_BLOCKS GUARDIAN_TOKEN_MIN_BLOCKS
#define KEY_SIZE ((uint64_t)KEY_BLOCKS * GUARDIAN_TOKEN_BLOCK_SIZE)

static const char interface_xml[] =
    "<node><interface name='" GUARDIAN_BUS_INTERFACE "'>"
    /* Whether Guardian and the camera are turned on, and whether they will be
     * when the user has unlocked the screen. Switching tells that the screen is
     * about to be locked, or has been, because of a change. */
    "<property name='Enabled' type='b' access='read'/>"
    "<property name='Camera' type='b' access='read'/>"
    "<property name='EnabledNext' type='b' access='read'/>"
    "<property name='CameraNext' type='b' access='read'/>"
    "<property name='Switching' type='b' access='read'/>"
    /* The time before hard locking, and the time to answer, as they are now. They
     * follow from the settings below. */
    "<property name='HardLockSeconds' type='u' access='read'/>"
    "<property name='AnswerSeconds' type='u' access='read'/>"
    /* "fast", "normal" or "slow", and how many seconds the normal time is. */
    "<property name='HardLock' type='s' access='read'/>"
    "<property name='HardLockNormal' type='u' access='read'/>"
    "<property name='AnswerTime' type='s' access='read'/>"
    "<property name='AnswerNormal' type='u' access='read'/>"
    /* Whether new security keys get check bits for the PIN. Otherwise, the PIN
     * must be shorter than PasswordLength, which is 0 if it is not known. */
    "<property name='PinBits' type='b' access='read'/>"
    "<property name='PasswordLength' type='u' access='read'/>"
    "<property name='Question' type='" GUARDIAN_QUESTION_TYPE "' access='read'/>"
    /* When the valid recovery code was made, or 0 if there is none. */
    "<property name='RecoveryCreated' type='x' access='read'/>"
    "<property name='KeyPresent' type='b' access='read'/>"
    "<property name='Armed' type='b' access='read'/>"
    /* The desktop did not lock the screen the last time it was asked to. */
    "<property name='LockFailed' type='b' access='read'/>"
    "<property name='DryRun' type='b' access='read'/>"
    "<property name='Keys' type='" GUARDIAN_KEYS_TYPE "' access='read'/>"
    /* No other cameras, keyboards or mice may be used to see that the user is
     * there. */
    "<property name='Cameras' type='" GUARDIAN_CAMERAS_TYPE "' access='read'/>"
    "<property name='Inputs' type='" GUARDIAN_INPUTS_TYPE "' access='read'/>"
    "<property name='Devices' type='" GUARDIAN_DEVICES_TYPE "' access='read'/>"
    /* Turn Guardian or the camera on or off. The screen is locked after a short
     * pause, and all changes take effect when the user has unlocked it. */
    "<method name='SetEnabled'><arg type='b' direction='in'/></method>"
    "<method name='SetCamera'><arg type='b' direction='in'/></method>"
    /* Takes the new values of the settings, which are the properties from
     * HardLock to PasswordLength.
     * Values that are left out are kept. Either all values are changed, or none. */
    "<method name='Change'><arg type='a{sv}' direction='in'/></method>"
    /* Takes the path of a device, a name for it, and the PIN if it is a security
     * key. The PIN is optional, and otherwise empty. */
    "<method name='AddKey'><arg type='s' direction='in'/>"
    "<arg type='s' direction='in'/>"
    "<arg type='s' direction='in'/></method>"
    /* Takes the ID of the key or other device, and the new name. */
    "<method name='RenameKey'><arg type='s' direction='in'/>"
    "<arg type='s' direction='in'/></method>"
    /* Takes the ID of a memory key, and whether the stick is only used as a key.
     * If it is, it is ejected when it has been checked, from the next time it is
     * inserted. */
    "<method name='SetKeyOnly'><arg type='s' direction='in'/>"
    "<arg type='b' direction='in'/></method>"
    "<method name='RemoveKey'><arg type='s' direction='in'/></method>"
    /* Returns a new recovery code. It becomes valid when the same program calls
     * ConfirmRecoveryCode with it, after the user has stored it. */
    "<method name='NewRecoveryCode'><arg type='s' direction='out'/></method>"
    "<method name='ConfirmRecoveryCode'><arg type='s' direction='in'/></method>"
    /* For testing: asks the user for a response, as in soft locking. */
    "<method name='Ask'/>"
    /* The user has been inactive. Asks for a response unless a key is connected
     * or the screen is locked. */
    "<method name='AskIdle'/>"
    /* The user responded to the question. */
    "<method name='Answer'/>"
    "</interface></node>";

struct service {
    struct guardian_monitor monitor;
    char *settings_path;
    struct guardian_recovery recovery;
    char *recovery_path;
    char *recovery_owner; /* The program that asked for the pending code. */
    GDBusNodeInfo *node;
    GDBusConnection *bus;
    GMainLoop *loop;
    char *stop_marker; /* NULL unless started by systemd. */
    gint64 started_us;
    bool session_bus;
    bool adding;
    bool failed;
};

/* A method call that waits for authorization. */
struct request {
    struct service *service;
    GDBusMethodInvocation *invocation;
};

/* A key that is being registered, in a thread of its own. */
struct addition {
    struct service *service;
    GDBusMethodInvocation *invocation;
    struct guardian_key *key;
    bool security;
    bool simulated;
    char *path;       /* The key file, or the security device. */
    char *state_path; /* Memory keys only. */
    char *pin;        /* Security keys only, and optional. */
    char *instance;   /* Security keys only. */
    bool pin_bits;    /* Make check bits for the PIN. */
};

static void add_keys(GVariantBuilder *list, const char *kind,
                     const struct guardian_keys *keys)
{
    for (guint i = 0; i < keys->list->len; i++) {
        const struct guardian_key *key = g_ptr_array_index(keys->list, i);
        g_variant_builder_add(list, "(ssssxbbb)", kind, key->id, key->name,
                              key->detail, (gint64)key->last_used,
                              key->connected, key->pin, key->only_key);
    }
}

static GVariant *list_keys(const struct guardian_monitor *monitor)
{
    GVariantBuilder list;

    g_variant_builder_init(&list, G_VARIANT_TYPE(GUARDIAN_KEYS_TYPE));
    add_keys(&list, GUARDIAN_KIND_MEMORY, &monitor->memory_keys);
    add_keys(&list, GUARDIAN_KIND_SECURITY, &monitor->security_keys);
    return g_variant_builder_end(&list);
}

static GVariant *list_cameras(const struct guardian_monitor *monitor)
{
    const struct guardian_allowlist *cameras = &monitor->lists[GUARDIAN_CAMERAS];
    GVariantBuilder list;

    g_variant_builder_init(&list, G_VARIANT_TYPE(GUARDIAN_CAMERAS_TYPE));
    for (guint i = 0; i < cameras->allowed.list->len; i++) {
        const struct guardian_key *camera =
            g_ptr_array_index(cameras->allowed.list, i);
        const struct guardian_peripheral *device = guardian_peripherals_find_id(
            &cameras->connected, camera->device_id);
        g_variant_builder_add(&list, "(sssbs)", camera->id, camera->name,
                              camera->detail, device != NULL,
                              device != NULL ? device->node : "");
    }
    return g_variant_builder_end(&list);
}

static GVariant *list_inputs(const struct guardian_monitor *monitor)
{
    const GPtrArray *inputs = monitor->lists[GUARDIAN_INPUTS].allowed.list;
    GVariantBuilder list;

    g_variant_builder_init(&list, G_VARIANT_TYPE(GUARDIAN_INPUTS_TYPE));
    for (guint i = 0; i < inputs->len; i++) {
        const struct guardian_key *input = g_ptr_array_index(inputs, i);
        const bool both = g_str_has_suffix(input->device_id, GUARDIAN_IS_BOTH);
        g_variant_builder_add(
            &list, "(sssbbb)", input->id, input->name, input->detail,
            input->connected,
            both || g_str_has_suffix(input->device_id, GUARDIAN_IS_KEYBOARD),
            both || g_str_has_suffix(input->device_id, GUARDIAN_IS_MOUSE));
    }
    return g_variant_builder_end(&list);
}

static bool is_allowed(const struct guardian_allowlist *list,
                       const struct guardian_peripheral *device)
{
    for (guint i = 0; i < list->allowed.list->len; i++) {
        const struct guardian_key *other =
            g_ptr_array_index(list->allowed.list, i);
        if (strcmp(other->device_id, device->device_id) == 0) {
            return true;
        }
    }
    return false;
}

static void add_peripherals(GVariantBuilder *devices, const char *kind,
                            const struct guardian_allowlist *list)
{
    const GPtrArray *connected = list->connected.list;

    for (guint i = 0; connected != NULL && i < connected->len; i++) {
        const struct guardian_peripheral *device =
            g_ptr_array_index(connected, i);
        if (!is_allowed(list, device)) {
            g_variant_builder_add(devices, "(ssssb)", kind, device->path,
                                  device->label, device->detail, FALSE);
        }
    }
}

/* A stick is suitable if there is room for the key, and it does not already
 * hold one of the registered keys. */
static bool is_suitable(const struct guardian_monitor *monitor,
                        const struct guardian_volume *volume)
{
    for (guint i = 0; i < monitor->memory_keys.list->len; i++) {
        const struct guardian_key *key =
            g_ptr_array_index(monitor->memory_keys.list, i);
        if (key->connected) {
            char *directory = g_path_get_dirname(key->path);
            const bool same = g_str_equal(directory, volume->path)
                || (volume->device != 0 && volume->device == key->device);
            g_free(directory);
            if (same) {
                return false;
            }
        }
    }
    return guardian_volume_has_room(volume, KEY_SIZE);
}

static GVariant *list_devices(const struct guardian_monitor *monitor)
{
    const GPtrArray *volumes = monitor->volumes.list;
    const GPtrArray *devices = monitor->devices.list;
    GVariantBuilder list;

    g_variant_builder_init(&list, G_VARIANT_TYPE(GUARDIAN_DEVICES_TYPE));
    for (guint i = 0; volumes != NULL && i < volumes->len; i++) {
        const struct guardian_volume *volume = g_ptr_array_index(volumes, i);
        if (is_suitable(monitor, volume)) {
            g_variant_builder_add(&list, "(ssssb)", GUARDIAN_KIND_MEMORY,
                                  volume->path, volume->label, volume->serial,
                                  FALSE);
        }
    }
    for (guint i = 0; devices != NULL && i < devices->len; i++) {
        const struct guardian_security_device *device =
            g_ptr_array_index(devices, i);
        if (device->state == GUARDIAN_SECURITY_UNKNOWN) {
            g_variant_builder_add(&list, "(ssssb)", GUARDIAN_KIND_SECURITY,
                                  device->path, device->label, device->detail,
                                  device->has_pin);
        }
    }
    add_peripherals(&list, GUARDIAN_KIND_CAMERA,
                    &monitor->lists[GUARDIAN_CAMERAS]);
    add_peripherals(&list, GUARDIAN_KIND_INPUT, &monitor->lists[GUARDIAN_INPUTS]);
    return g_variant_builder_end(&list);
}

static GVariant *get_property(GDBusConnection *bus, const char *sender,
                              const char *path, const char *interface,
                              const char *name, GError **error, gpointer data)
{
    const struct service *service = data;
    const struct guardian_monitor *monitor = &service->monitor;

    (void)bus;
    (void)sender;
    (void)path;
    (void)interface;
    if (g_str_equal(name, "Enabled")) {
        return g_variant_new_boolean(monitor->settings.switches.enabled);
    }
    if (g_str_equal(name, "Switching")) {
        return g_variant_new_boolean(monitor->change.stage
                                     != GUARDIAN_SWITCH_IDLE);
    }
    if (g_str_equal(name, "Camera")) {
        return g_variant_new_boolean(monitor->settings.switches.camera);
    }
    if (g_str_equal(name, "EnabledNext")) {
        return g_variant_new_boolean(guardian_monitor_wanted(monitor).enabled);
    }
    if (g_str_equal(name, "CameraNext")) {
        return g_variant_new_boolean(guardian_monitor_wanted(monitor).camera);
    }
    if (g_str_equal(name, "HardLockSeconds")) {
        return g_variant_new_uint32(
            guardian_wait_seconds(&monitor->settings.hard_lock));
    }
    if (g_str_equal(name, "AnswerSeconds")) {
        return g_variant_new_uint32(
            guardian_wait_seconds(&monitor->settings.answer));
    }
    if (g_str_equal(name, "HardLock")) {
        return g_variant_new_string(
            guardian_pace_name(monitor->settings.hard_lock.pace));
    }
    if (g_str_equal(name, "HardLockNormal")) {
        return g_variant_new_uint32(monitor->settings.hard_lock.normal);
    }
    if (g_str_equal(name, "AnswerTime")) {
        return g_variant_new_string(
            guardian_pace_name(monitor->settings.answer.pace));
    }
    if (g_str_equal(name, "AnswerNormal")) {
        return g_variant_new_uint32(monitor->settings.answer.normal);
    }
    if (g_str_equal(name, "Question")) {
        return g_variant_new(GUARDIAN_QUESTION_TYPE, monitor->question.asked_ms,
                             monitor->question.deadline_ms);
    }
    if (g_str_equal(name, "PinBits")) {
        return g_variant_new_boolean(monitor->settings.pin_bits);
    }
    if (g_str_equal(name, "PasswordLength")) {
        return g_variant_new_uint32(monitor->settings.password_length);
    }
    if (g_str_equal(name, "RecoveryCreated")) {
        return g_variant_new_int64(service->recovery.created);
    }
    if (g_str_equal(name, "Keys")) {
        return list_keys(monitor);
    }
    if (g_str_equal(name, "Cameras")) {
        return list_cameras(monitor);
    }
    if (g_str_equal(name, "Inputs")) {
        return list_inputs(monitor);
    }
    if (g_str_equal(name, "Devices")) {
        return list_devices(monitor);
    }
    if (g_str_equal(name, "KeyPresent")) {
        return g_variant_new_boolean(guardian_monitor_has_key(monitor));
    }
    if (g_str_equal(name, "Armed")) {
        return g_variant_new_boolean(monitor->watch.armed);
    }
    if (g_str_equal(name, "LockFailed")) {
        return g_variant_new_boolean(monitor->lock_failed);
    }
    if (g_str_equal(name, "DryRun")) {
        return g_variant_new_boolean(monitor->dry_run);
    }
    g_set_error(error, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_PROPERTY,
                "Unknown property");
    return NULL;
}

static void announce_change(const struct service *service)
{
    static const char *const names[] = {
        "Enabled", "Camera", "EnabledNext", "CameraNext", "Switching",
        "HardLockSeconds", "AnswerSeconds", "HardLock", "HardLockNormal",
        "AnswerTime", "AnswerNormal", "Question", "PinBits", "PasswordLength",
        "RecoveryCreated", "KeyPresent", "Armed", "LockFailed", "DryRun",
        "Keys", "Cameras", "Inputs", "Devices"
    };
    GVariantBuilder changed;

    if (service->bus == NULL) {
        return;
    }
    g_variant_builder_init(&changed, G_VARIANT_TYPE("a{sv}"));
    for (size_t i = 0; i < G_N_ELEMENTS(names); i++) {
        g_variant_builder_add(&changed, "{sv}", names[i],
                              get_property(NULL, NULL, NULL, NULL, names[i],
                                           NULL, (gpointer)(uintptr_t)service));
    }
    g_dbus_connection_emit_signal(
        service->bus, NULL, GUARDIAN_BUS_PATH,
        "org.freedesktop.DBus.Properties", "PropertiesChanged",
        g_variant_new("(sa{sv}as)", GUARDIAN_BUS_INTERFACE, &changed, NULL),
        NULL);
}

static bool read_changes(GVariant *arguments,
                         struct guardian_settings *settings)
{
    GVariantIter *changes = NULL;
    GVariant *value = NULL;
    const char *name = NULL;
    bool valid = true;

    g_variant_get(arguments, "(a{sv})", &changes);
    while (g_variant_iter_next(changes, "{&sv}", &name, &value)) {
        if (g_str_equal(name, "PinBits")
            && g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN)) {
            settings->pin_bits = g_variant_get_boolean(value);
        } else if (g_str_equal(name, "AnswerNormal")
                   && g_variant_is_of_type(value, G_VARIANT_TYPE_UINT32)) {
            valid = guardian_settings_set_answer_normal(
                        settings, g_variant_get_uint32(value)) && valid;
        } else if (g_str_equal(name, "PasswordLength")
                   && g_variant_is_of_type(value, G_VARIANT_TYPE_UINT32)) {
            valid = guardian_settings_set_password_length(
                        settings, g_variant_get_uint32(value)) && valid;
        } else if (g_str_equal(name, "HardLockNormal")
                   && g_variant_is_of_type(value, G_VARIANT_TYPE_UINT32)) {
            valid = guardian_settings_set_hard_lock_normal(
                settings, g_variant_get_uint32(value)) && valid;
        } else if (g_str_equal(name, "HardLock")
                   && g_variant_is_of_type(value, G_VARIANT_TYPE_STRING)) {
            valid = guardian_wait_set_pace(
                &settings->hard_lock, g_variant_get_string(value, NULL))
                && valid;
        } else if (g_str_equal(name, "AnswerTime")
                   && g_variant_is_of_type(value, G_VARIANT_TYPE_STRING)) {
            valid = guardian_wait_set_pace(
                &settings->answer, g_variant_get_string(value, NULL)) && valid;
        } else {
            valid = false;
        }
        g_variant_unref(value);
    }
    g_variant_iter_free(changes);
    return valid;
}

static void return_error(GDBusMethodInvocation *invocation, const char *name)
{
    g_dbus_method_invocation_return_dbus_error(invocation, name, name);
}

/* Finishes a call, and tells everyone if it changed something. */
static void finish(const struct service *service,
                   GDBusMethodInvocation *invocation, bool ok)
{
    if (ok) {
        announce_change(service);
        g_dbus_method_invocation_return_value(invocation, NULL);
    } else {
        return_error(invocation, GUARDIAN_ERROR_FAILED);
    }
}

/* Checks, saves and applies the changes, in that order. */
static void change_settings(struct service *service,
                            GDBusMethodInvocation *invocation,
                            GVariant *arguments)
{
    struct guardian_settings settings = service->monitor.settings;

    if (!read_changes(arguments, &settings)) {
        return_error(invocation, GUARDIAN_ERROR_INVALID);
        return;
    }
    const bool ok = guardian_settings_save(service->settings_path, &settings);
    if (ok) {
        guardian_monitor_apply(&service->monitor, &settings);
    }
    finish(service, invocation, ok);
}

/* Turns Guardian or the camera on or off, depending on the method. */
static void set_switch(struct service *service,
                       GDBusMethodInvocation *invocation, GVariant *arguments)
{
    struct guardian_switches wanted =
        guardian_monitor_wanted(&service->monitor);
    gboolean on = TRUE;

    g_variant_get(arguments, "(b)", &on);
    if (g_str_equal(g_dbus_method_invocation_get_method_name(invocation),
                    "SetCamera")) {
        wanted.camera = on;
    } else {
        wanted.enabled = on;
    }
    if (!guardian_monitor_switch(&service->monitor, wanted)) {
        return_error(invocation, GUARDIAN_ERROR_INVALID);
        return;
    }
    finish(service, invocation, true);
}

static void free_addition(gpointer data)
{
    struct addition *addition = data;

    g_clear_pointer(&addition->key, guardian_key_free);
    g_free(addition->path);
    g_free(addition->state_path);
    g_free(addition->instance);
    if (addition->pin != NULL) {
        explicit_bzero(addition->pin, strlen(addition->pin));
        g_free(addition->pin);
    }
    g_free(addition);
}

static void register_key(GTask *task, gpointer source, gpointer data,
                         GCancellable *cancellable)
{
    const struct addition *addition = data;
    enum guardian_security_result result = GUARDIAN_SECURITY_FAILED;

    (void)source;
    (void)cancellable;
    if (addition->security) {
        result = guardian_security_register(addition->path, addition->simulated,
                                            addition->pin, addition->key);
        if (result == GUARDIAN_SECURITY_REGISTERED && addition->pin_bits) {
            addition->key->has_pin_bits = guardian_pin_make_bits(
                addition->pin, &addition->key->pin_bits);
            if (!addition->key->has_pin_bits) {
                result = GUARDIAN_SECURITY_FAILED;
            }
        }
    } else if (guardian_token_enroll(addition->path, addition->state_path,
                                     KEY_BLOCKS)) {
        result = GUARDIAN_SECURITY_REGISTERED;
    }
    g_task_return_int(task, (gssize)result);
}

/* Records what became of a security device that was being registered. */
static void release_device(struct service *service, const char *path,
                           const char *instance, const char *key_id)
{
    struct guardian_security_device *device =
        guardian_security_find(&service->monitor.devices, path);

    /* Another device may have taken its place. */
    if (device == NULL || device->state != GUARDIAN_SECURITY_BUSY
        || strcmp(device->instance, instance) != 0) {
        return;
    }
    service->monitor.devices.changed = true;
    if (key_id != NULL) {
        device->state = GUARDIAN_SECURITY_KNOWN;
        g_strlcpy(device->key_id, key_id, sizeof device->key_id);
    } else {
        device->state = GUARDIAN_SECURITY_UNKNOWN;
    }
}

static void on_registered(GObject *source, GAsyncResult *result, gpointer data)
{
    struct addition *addition = data;
    struct service *service = addition->service;
    struct guardian_monitor *monitor = &service->monitor;
    const gssize outcome = g_task_propagate_int(G_TASK(result), NULL);
    const bool registered = outcome == GUARDIAN_SECURITY_REGISTERED;

    (void)source;
    service->adding = false;
    const bool added = registered
        && guardian_keys_add(addition->security ? &monitor->security_keys
                                                : &monitor->memory_keys,
                             addition->key);
    if (addition->security) {
        release_device(service, addition->path, addition->instance,
                       added ? addition->key->id : NULL);
    } else if (registered && !added) {
        unlink(addition->path);
        unlink(addition->state_path);
    }
    if (added) {
        addition->key = NULL; /* Now owned by the list. */
    }
    if (outcome == GUARDIAN_SECURITY_WRONG_PIN) {
        return_error(addition->invocation, GUARDIAN_ERROR_WRONG_PIN);
        return;
    }
    guardian_monitor_poll(monitor);
    finish(service, addition->invocation, added);
}

/* Prepares the registration of a key on the device with the given path. Returns
 * NULL if there is no such device, or it or the name cannot be used. */
static struct addition *prepare_addition(struct service *service,
                                         const char *path, const char *name,
                                         const char *pin)
{
    struct guardian_monitor *monitor = &service->monitor;
    const struct guardian_volume *volume = monitor->volumes.list != NULL
        ? guardian_volumes_find(&monitor->volumes, path) : NULL;
    struct guardian_security_device *device =
        guardian_security_find(&monitor->devices, path);
    struct guardian_key *key = NULL;
    struct addition *addition = NULL;

    if (volume != NULL && is_suitable(monitor, volume)
        && monitor->memory_keys.list->len < GUARDIAN_MAX_KEYS) {
        key = guardian_key_new(name, volume->serial);
    } else if (device != NULL && device->state == GUARDIAN_SECURITY_UNKNOWN
               && monitor->security_keys.list->len < GUARDIAN_MAX_KEYS) {
        key = guardian_key_new(name, device->detail);
    }
    if (key == NULL) {
        return NULL;
    }
    addition = g_new0(struct addition, 1);
    addition->service = service;
    addition->key = key;
    if (volume != NULL) {
        char *file_name = guardian_key_file_name(key->id);
        addition->path = g_build_filename(volume->path, file_name, NULL);
        addition->state_path =
            guardian_keys_state_path(&monitor->memory_keys, key->id);
        g_free(file_name);
    } else {
        addition->security = true;
        addition->simulated = monitor->devices.simulated != NULL;
        addition->path = g_strdup(path);
        addition->instance = g_strdup(device->instance);
        addition->pin = pin[0] != '\0' ? g_strdup(pin) : NULL;
        addition->pin_bits =
            addition->pin != NULL && monitor->settings.pin_bits;
        device->state = GUARDIAN_SECURITY_BUSY;
    }
    return addition;
}

/* Why the PIN could not be told from a password at the login, or NULL. */
static const char *pin_problem(const struct guardian_settings *settings,
                               const char *pin)
{
    if (pin[0] == '\0' || settings->pin_bits) {
        return NULL;
    }
    if (settings->password_length == 0) {
        return GUARDIAN_ERROR_UNKNOWN_LENGTH;
    }
    return guardian_pin_is_short(pin, settings->password_length)
        ? NULL : GUARDIAN_ERROR_LONG_PIN;
}

/* Nothing has to be read from the device, so a camera is not turned on. */
static void add_peripheral(struct service *service,
                           GDBusMethodInvocation *invocation,
                           struct guardian_allowlist *list,
                           const struct guardian_peripheral *connected,
                           const char *name)
{
    struct guardian_key *device = is_allowed(list, connected)
        ? NULL : guardian_key_new(name, connected->detail);

    if (device == NULL
        || !guardian_key_set_device_id(device, connected->device_id)) {
        g_clear_pointer(&device, guardian_key_free);
        return_error(invocation, GUARDIAN_ERROR_INVALID);
        return;
    }
    const bool added = guardian_keys_add(&list->allowed, device);
    if (added) {
        guardian_monitor_poll(&service->monitor);
    } else {
        guardian_key_free(device);
    }
    finish(service, invocation, added);
}

/* Writing to a slow stick, or waiting for a touch, takes a while, and must not
 * stop the service from watching the other keys. */
static void add_key(struct service *service, GDBusMethodInvocation *invocation,
                    GVariant *arguments)
{
    const char *path = NULL;
    const char *name = NULL;
    const char *pin = NULL;

    g_variant_get(arguments, "(&s&s&s)", &path, &name, &pin);
    for (int i = 0; i < GUARDIAN_ALLOWLISTS; i++) {
        struct guardian_allowlist *list = &service->monitor.lists[i];
        const struct guardian_peripheral *device =
            guardian_peripherals_find(&list->connected, path);
        if (device != NULL) {
            add_peripheral(service, invocation, list, device, name);
            return;
        }
    }
    const char *problem = pin_problem(&service->monitor.settings, pin);
    if (problem != NULL) {
        /* The PIN has not been sent to the key. */
        return_error(invocation, problem);
        return;
    }
    struct addition *addition =
        service->adding ? NULL : prepare_addition(service, path, name, pin);
    if (addition == NULL) {
        return_error(invocation, GUARDIAN_ERROR_INVALID);
        return;
    }
    addition->invocation = invocation;
    service->adding = true;
    GTask *task = g_task_new(NULL, NULL, on_registered, addition);
    g_task_set_task_data(task, addition, free_addition);
    g_task_run_in_thread(task, register_key);
    g_object_unref(task);
}

static void rename_key(struct service *service,
                       GDBusMethodInvocation *invocation, GVariant *arguments)
{
    const char *id = NULL;
    const char *name = NULL;

    g_variant_get(arguments, "(&s&s)", &id, &name);
    struct guardian_keys *keys = NULL;
    struct guardian_key *key =
        guardian_monitor_find_key(&service->monitor, id, &keys);
    if (key == NULL || !guardian_key_set_name(key, name)) {
        return_error(invocation, GUARDIAN_ERROR_INVALID);
        return;
    }
    finish(service, invocation, guardian_keys_save(keys, key));
}

static void set_key_only(struct service *service,
                         GDBusMethodInvocation *invocation, GVariant *arguments)
{
    const char *id = NULL;
    gboolean only = FALSE;

    g_variant_get(arguments, "(&sb)", &id, &only);
    struct guardian_keys *keys = &service->monitor.memory_keys;
    struct guardian_key *key = guardian_keys_find(keys, id);
    if (key == NULL) {
        return_error(invocation, GUARDIAN_ERROR_INVALID);
        return;
    }
    const bool before = key->only_key;
    key->only_key = only;
    const bool saved = guardian_keys_save(keys, key);
    if (!saved) {
        key->only_key = before;
    }
    finish(service, invocation, saved);
}

static void remove_key(struct service *service,
                       GDBusMethodInvocation *invocation, GVariant *arguments)
{
    const char *id = NULL;

    g_variant_get(arguments, "(&s)", &id);
    if (guardian_monitor_find_key(&service->monitor, id, NULL) == NULL) {
        return_error(invocation, GUARDIAN_ERROR_INVALID);
        return;
    }
    finish(service, invocation,
           guardian_monitor_remove_key(&service->monitor, id));
}

static void new_recovery_code(struct service *service,
                              GDBusMethodInvocation *invocation)
{
    char code[GUARDIAN_RECOVERY_CODE_SIZE];

    if (!guardian_recovery_renew(&service->recovery, code)) {
        return_error(invocation, GUARDIAN_ERROR_FAILED);
        return;
    }
    g_set_str(&service->recovery_owner,
              g_dbus_method_invocation_get_sender(invocation));
    g_dbus_method_invocation_return_value(invocation,
                                          g_variant_new("(s)", code));
    explicit_bzero(code, sizeof code);
}

static void confirm_recovery_code(struct service *service,
                                  GDBusMethodInvocation *invocation,
                                  GVariant *arguments)
{
    const char *code = NULL;

    g_variant_get(arguments, "(&s)", &code);
    if (g_strcmp0(service->recovery_owner,
                  g_dbus_method_invocation_get_sender(invocation)) != 0
        || !guardian_recovery_confirm(&service->recovery,
                                      service->recovery_path, code)) {
        return_error(invocation, GUARDIAN_ERROR_INVALID);
        return;
    }
    finish(service, invocation, true);
}

static bool is_switch(const char *method)
{
    return g_str_equal(method, "SetEnabled") || g_str_equal(method, "SetCamera");
}

/* Calls that need no password, but must come from the user at the screen. The
 * worst that AskIdle can do is to lock the screen. */
static bool is_for_active_user(const char *method)
{
    return is_switch(method) || g_str_equal(method, "AskIdle");
}

/* Carries out an authorized call. */
static void perform(struct service *service, GDBusMethodInvocation *invocation)
{
    const char *method = g_dbus_method_invocation_get_method_name(invocation);
    GVariant *arguments = g_dbus_method_invocation_get_parameters(invocation);

    if (g_str_equal(method, "Change")) {
        change_settings(service, invocation, arguments);
    } else if (is_switch(method)) {
        set_switch(service, invocation, arguments);
    } else if (g_str_equal(method, "AddKey")) {
        add_key(service, invocation, arguments);
    } else if (g_str_equal(method, "RenameKey")) {
        rename_key(service, invocation, arguments);
    } else if (g_str_equal(method, "SetKeyOnly")) {
        set_key_only(service, invocation, arguments);
    } else if (g_str_equal(method, "RemoveKey")) {
        remove_key(service, invocation, arguments);
    } else if (g_str_equal(method, "NewRecoveryCode")) {
        new_recovery_code(service, invocation);
    } else if (g_str_equal(method, "Ask")) {
        finish(service, invocation, guardian_monitor_ask(&service->monitor));
    } else if (g_str_equal(method, "AskIdle")) {
        finish(service, invocation,
               guardian_monitor_ask_idle(&service->monitor));
    } else {
        return_error(invocation, GUARDIAN_ERROR_INVALID);
    }
}

static void on_authorization(GObject *source, GAsyncResult *result,
                             gpointer data)
{
    struct request *request = data;
    PolkitAuthorizationResult *answer =
        polkit_authority_check_authorization_finish(POLKIT_AUTHORITY(source),
                                                    result, NULL);

    if (answer != NULL
        && polkit_authorization_result_get_is_authorized(answer)) {
        perform(request->service, request->invocation);
    } else {
        g_dbus_method_invocation_return_dbus_error(
            request->invocation, GUARDIAN_ERROR_NOT_AUTHORIZED,
            "Not authorized");
    }
    g_clear_object(&answer);
    g_free(request);
}

static void on_method_call(GDBusConnection *bus, const char *sender,
                           const char *path, const char *interface,
                           const char *method, GVariant *arguments,
                           GDBusMethodInvocation *invocation, gpointer data)
{
    struct service *service = data;

    (void)bus;
    (void)path;
    (void)interface;
    if (g_str_equal(method, "Answer")) {
        /* This changes nothing. It shows that the user is there. */
        if (guardian_monitor_answer(&service->monitor)) {
            finish(service, invocation, true);
        } else {
            return_error(invocation, GUARDIAN_ERROR_INVALID);
        }
        return;
    }
    if (g_str_equal(method, "ConfirmRecoveryCode")) {
        /* The second half of a change that was authorized when the code was
         * made. Only the program that got the code can complete it. */
        confirm_recovery_code(service, invocation, arguments);
        return;
    }
    if (service->session_bus) {
        /* Development only: everything runs as the same user. */
        perform(service, invocation);
        return;
    }

    PolkitAuthority *authority = polkit_authority_get_sync(NULL, NULL);
    if (authority == NULL) {
        g_dbus_method_invocation_return_dbus_error(
            invocation, GUARDIAN_ERROR_NOT_AUTHORIZED, "polkit is unavailable");
        return;
    }
    struct request *request = g_new0(struct request, 1);
    request->service = service;
    request->invocation = invocation;
    PolkitSubject *subject = polkit_system_bus_name_new(sender);
    polkit_authority_check_authorization(
        authority, subject,
        is_for_active_user(method) ? GUARDIAN_ACTION_SWITCH
                                   : GUARDIAN_ACTION_CONFIGURE,
        NULL,
        POLKIT_CHECK_AUTHORIZATION_FLAGS_ALLOW_USER_INTERACTION, NULL,
        on_authorization, request);
    g_object_unref(subject);
    g_object_unref(authority);
}

static void on_bus_acquired(GDBusConnection *bus, const char *name,
                            gpointer data)
{
    static const GDBusInterfaceVTable functions = {
        .method_call = on_method_call, .get_property = get_property
    };
    struct service *service = data;

    (void)name;
    if (g_dbus_connection_register_object(
            bus, GUARDIAN_BUS_PATH, service->node->interfaces[0], &functions,
            service, NULL, NULL) != 0) {
        service->bus = g_object_ref(bus);
    }
}

/* Without the bus name, nobody can control the service. Stop, so that the
 * problem is visible. */
static void on_name_lost(GDBusConnection *bus, const char *name, gpointer data)
{
    struct service *service = data;

    (void)bus;
    (void)name;
    g_printerr("%s\n", _("Could not connect to D-Bus, or another Guardian "
                         "service is already running."));
    service->failed = true;
    g_main_loop_quit(service->loop);
}

/* The script guardian-stopped locks the screen when this service has stopped,
 * unless the marker exists. Any error here leads to a lock. */
static void update_stop_marker(const struct service *service)
{
    const char *path = service->stop_marker;

    if (path == NULL) {
        return;
    }
    const bool exists = g_file_test(path, G_FILE_TEST_EXISTS);
    if (!service->monitor.settings.switches.enabled) {
        if (!exists && !g_file_set_contents(path, "", 0, NULL)) {
            g_printerr("%s: %s\n", path, g_strerror(errno));
        }
    } else if (exists
               && g_get_monotonic_time() - service->started_us >= STABLE_US
               && g_unlink(path) != 0) {
        g_printerr("%s: %s\n", path, g_strerror(errno));
    }
}

static gboolean on_poll(gpointer data)
{
    struct service *service = data;
    struct guardian_monitor *monitor = &service->monitor;
    const bool changed = guardian_monitor_poll(monitor);

    update_stop_marker(service);
    if (monitor->unsaved) {
        monitor->unsaved = false;
        if (!guardian_settings_save(service->settings_path,
                                    &monitor->settings)) {
            g_printerr("%s\n", _("Could not save the settings."));
        }
    }
    if (changed) {
        announce_change(service);
    }
    return G_SOURCE_CONTINUE;
}

static int run(bool session_bus, bool dry_run, bool never_locks, const char *state_dir,
               const char *simulated_drives,
               const char *simulated_security_keys,
               const char *simulated_cameras, const char *simulated_inputs)
{
    struct service service = {.session_bus = session_bus};
    struct guardian_settings settings;
    char *memory_path = g_build_filename(state_dir, "memory-keys", NULL);
    char *security_path = g_build_filename(state_dir, "security-keys", NULL);
    char *cameras_path = g_build_filename(state_dir, "cameras", NULL);
    char *inputs_path = g_build_filename(state_dir, "inputs", NULL);
    struct guardian_allowlist *cameras =
        &service.monitor.lists[GUARDIAN_CAMERAS];
    struct guardian_allowlist *inputs = &service.monitor.lists[GUARDIAN_INPUTS];
    const char *runtime_dir = g_getenv("RUNTIME_DIRECTORY");
    int status = EXIT_FAILURE;

    service.started_us = g_get_monotonic_time();
    if (runtime_dir != NULL) {
        service.stop_marker =
            g_build_filename(runtime_dir, "no-lock-on-stop", NULL);
    }
    service.settings_path = g_build_filename(state_dir, "settings.conf", NULL);
    service.recovery_path = g_build_filename(state_dir, "recovery.conf", NULL);
    service.monitor.volumes.simulated = simulated_drives;
    service.monitor.devices.simulated = simulated_security_keys;
    cameras->connected.find = guardian_cameras_find;
    cameras->connected.simulated = simulated_cameras;
    inputs->connected.find = guardian_inputs_find;
    inputs->connected.simulated = simulated_inputs;
    service.monitor.all_sessions = !session_bus;
    service.monitor.dry_run = dry_run;
    service.monitor.never_locks = never_locks;

    if (guardian_settings_load(service.settings_path, &settings)
        && guardian_recovery_load(service.recovery_path, &service.recovery)
        && guardian_keys_load(&service.monitor.memory_keys, GUARDIAN_MEMORY_KEY,
                              memory_path)
        && guardian_keys_load(&service.monitor.security_keys,
                              GUARDIAN_SECURITY_KEY, security_path)
        && guardian_keys_load(&cameras->allowed, GUARDIAN_PERIPHERAL,
                              cameras_path)
        && guardian_keys_load(&inputs->allowed, GUARDIAN_PERIPHERAL,
                              inputs_path)) {
        guardian_security_init();
        guardian_monitor_apply(&service.monitor, &settings);
        if (session_bus) {
            g_printerr("%s\n", _("Development mode: settings can be changed "
                                 "without a password."));
            if (!dry_run) {
                g_printerr("%s\n", _("The screen is locked for real."));
            }
        }
        service.node = g_dbus_node_info_new_for_xml(interface_xml, NULL);
        service.loop = g_main_loop_new(NULL, FALSE);
        const guint owner = g_bus_own_name(
            session_bus ? G_BUS_TYPE_SESSION : G_BUS_TYPE_SYSTEM,
            GUARDIAN_BUS_NAME, G_BUS_NAME_OWNER_FLAGS_DO_NOT_QUEUE,
            on_bus_acquired, NULL, on_name_lost, &service, NULL);
        guardian_monitor_poll(&service.monitor);
        g_timeout_add(POLL_INTERVAL_MS, on_poll, &service);
        g_main_loop_run(service.loop);
        g_bus_unown_name(owner);
        g_clear_object(&service.bus);
        g_main_loop_unref(service.loop);
        g_dbus_node_info_unref(service.node);
        status = service.failed ? EXIT_FAILURE : EXIT_SUCCESS;
    } else {
        g_printerr("%s\n", _("The settings are damaged or can be accessed by "
                             "others. Stopping."));
    }
    g_free(service.stop_marker);
    g_free(service.settings_path);
    g_free(service.recovery_path);
    g_free(service.recovery_owner);
    guardian_keys_free(&service.monitor.memory_keys);
    guardian_keys_free(&service.monitor.security_keys);
    for (int i = 0; i < GUARDIAN_ALLOWLISTS; i++) {
        guardian_keys_free(&service.monitor.lists[i].allowed);
        guardian_peripherals_free(&service.monitor.lists[i].connected);
    }
    guardian_security_free(&service.monitor.devices);
    guardian_volumes_free(&service.monitor.volumes);
    g_free(memory_path);
    g_free(security_path);
    g_free(cameras_path);
    g_free(inputs_path);
    return status;
}

int main(int argc, char **argv)
{
    static gboolean session_bus = FALSE;
    static gboolean dry_run = FALSE;
    static gboolean never_locks = FALSE;
    static gboolean version = FALSE;
    static char *state_dir = NULL;
    static char *simulated_drives = NULL;
    static char *simulated_security_keys = NULL;
    static char *simulated_cameras = NULL;
    static char *simulated_inputs = NULL;
    static const GOptionEntry options[] = {
        {"session-bus", 0, 0, G_OPTION_ARG_NONE, &session_bus,
         N_("Run as the current user, for development"), NULL},
        {"state-dir", 0, 0, G_OPTION_ARG_FILENAME, &state_dir,
         N_("Directory for settings and key state"), N_("DIRECTORY")},
        {"simulate-drives", 0, 0, G_OPTION_ARG_FILENAME, &simulated_drives,
         N_("Treat each directory in DIRECTORY as a memory stick"),
         N_("DIRECTORY")},
        {"simulate-security-keys", 0, 0, G_OPTION_ARG_FILENAME,
         &simulated_security_keys,
         N_("Treat each file in DIRECTORY as a security key"),
         N_("DIRECTORY")},
        {"simulate-cameras", 0, 0, G_OPTION_ARG_FILENAME, &simulated_cameras,
         N_("Treat each file in DIRECTORY as a camera"), N_("DIRECTORY")},
        {"simulate-inputs", 0, 0, G_OPTION_ARG_FILENAME, &simulated_inputs,
         N_("Treat each file in DIRECTORY as a keyboard or mouse"),
         N_("DIRECTORY")},
        {"dry-run", 0, 0, G_OPTION_ARG_NONE, &dry_run,
         N_("Say when the screen would be locked, but do not lock it"), NULL},
        {"simulate-lock-failure", 0, 0, G_OPTION_ARG_NONE, &never_locks,
         N_("In a dry run, act as if the desktop never locks the screen"),
         NULL},
        {"version", 0, 0, G_OPTION_ARG_NONE, &version,
         N_("Show the version"), NULL},
        {NULL, 0, 0, G_OPTION_ARG_NONE, NULL, NULL, NULL}
    };
    /* Restrict the process before doing anything else. */
    const bool ready = guardian_process_restrict() && guardian_token_init();
    GError *error = NULL;

    setlocale(LC_ALL, "");
    bindtextdomain(GUARDIAN_TEXT_DOMAIN, GUARDIAN_LOCALE_DIR);
    bind_textdomain_codeset(GUARDIAN_TEXT_DOMAIN, "UTF-8");
    textdomain(GUARDIAN_TEXT_DOMAIN);

    if (!ready) {
        g_printerr("%s", _("Could not restrict the process. Stopping.\n"));
        return EXIT_FAILURE;
    }
    GOptionContext *context = g_option_context_new(NULL);
    g_option_context_add_main_entries(context, options, GUARDIAN_TEXT_DOMAIN);
    const bool parsed = g_option_context_parse(context, &argc, &argv, &error);
    g_option_context_free(context);
    if (!parsed) {
        g_printerr("%s\n", error->message);
        g_error_free(error);
        return EXIT_FAILURE;
    }
    if (argc > 1 || ((simulated_drives != NULL || simulated_security_keys != NULL
                      || simulated_cameras != NULL || simulated_inputs != NULL)
                     && !session_bus)
        || (never_locks && !dry_run)) {
        g_printerr("%s", _("Unknown arguments. Try --help.\n"));
        return EXIT_FAILURE;
    }
    if (version) {
        g_print("guardiand %s\n", GUARDIAN_VERSION);
        return EXIT_SUCCESS;
    }
    return run(session_bus, dry_run, never_locks,
               state_dir != NULL ? state_dir : DEFAULT_STATE_DIR,
               simulated_drives, simulated_security_keys, simulated_cameras,
               simulated_inputs);
}
