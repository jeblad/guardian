/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "daemon/security.h"

#include <fido.h>
#include <fido/es256.h>
#include <gio/gio.h>
#include <string.h>
#include <unistd.h>

#define RELYING_PARTY "io.github.jeblad.guardian"
#define DEVICE_CLASS "/sys/class/hidraw"
#define MAX_DEVICES 64U
#define CHALLENGE_SIZE 32U
#define TOUCH_TIMEOUT_MS 30000
#define CHECK_TIMEOUT_MS 2000
/* A new device is not accessible until udev has set its permissions, so keep
 * looking for a few polls. */
#define RESCANS 8U
/* A key blocks itself for good after eight wrong PINs in a row. Stay well away
 * from that. */
#define MIN_PIN_ATTEMPTS 4

enum answer { ANSWER_ERROR = 0, ANSWER_NO, ANSWER_TOUCH_NEEDED, ANSWER_YES };

/* One check of a device, in a thread of its own. It has copies of everything it
 * needs, since the lists may change in the meantime. */
struct check {
    struct guardian_security_devices *devices;
    char *path;
    char *instance;
    bool simulated;
    GPtrArray *keys; /* struct guardian_key */
    char found[GUARDIAN_KEY_ID_SIZE];
    bool has_pin;
};

void guardian_security_init(void)
{
    fido_init(0);
}

static void free_device(gpointer data)
{
    struct guardian_security_device *device = data;

    g_free(device->path);
    g_free(device->instance);
    g_free(device->label);
    g_free(device->detail);
    g_free(device);
}

static enum answer confirm_simulated(const char *path, GBytes *credential)
{
    char *text = NULL;
    gsize length = 0;
    enum answer answer = ANSWER_ERROR;

    if (g_file_get_contents(path, &text, &length, NULL)) {
        GBytes *found = g_bytes_new_take(text, length);
        answer = g_bytes_equal(found, credential) ? ANSWER_YES : ANSWER_NO;
        g_bytes_unref(found);
    }
    return answer;
}

/* Asks the device to sign a random challenge. No PIN is involved. Unless touch
 * is set, the device must answer without being touched. */
static enum answer confirm(const char *path, const struct guardian_key *key,
                           bool touch)
{
    unsigned char challenge[CHALLENGE_SIZE];
    gsize size = 0;
    const unsigned char *id = g_bytes_get_data(key->credential, &size);
    enum answer answer = ANSWER_ERROR;
    fido_dev_t *device = fido_dev_new();
    fido_assert_t *assertion = fido_assert_new();
    es256_pk_t *public_key = es256_pk_new();

    if (device != NULL && assertion != NULL && public_key != NULL
        && es256_pk_from_ptr(public_key, key->public_key,
                             sizeof key->public_key) == FIDO_OK
        && getentropy(challenge, sizeof challenge) == 0
        && fido_dev_open(device, path) == FIDO_OK) {
        fido_dev_set_timeout(device,
                             touch ? TOUCH_TIMEOUT_MS : CHECK_TIMEOUT_MS);
        if (fido_assert_set_clientdata(assertion, challenge, sizeof challenge)
                == FIDO_OK
            && fido_assert_set_rp(assertion, RELYING_PARTY) == FIDO_OK
            && fido_assert_allow_cred(assertion, id, size) == FIDO_OK
            && fido_assert_set_up(assertion,
                                  touch ? FIDO_OPT_TRUE : FIDO_OPT_FALSE)
                == FIDO_OK) {
            const int result = fido_dev_get_assert(device, assertion, NULL);
            if (result == FIDO_OK) {
                answer = fido_assert_count(assertion) == 1
                        && fido_assert_verify(assertion, 0, COSE_ES256,
                                              public_key) == FIDO_OK
                    ? ANSWER_YES : ANSWER_NO;
            } else if (result == FIDO_ERR_NO_CREDENTIALS
                       || result == FIDO_ERR_INVALID_CREDENTIAL) {
                answer = ANSWER_NO;
            } else if (result == FIDO_ERR_USER_PRESENCE_REQUIRED
                       || result == FIDO_ERR_UP_REQUIRED) {
                /* The device claims to know the key, but does not prove it. */
                answer = ANSWER_TOUCH_NEEDED;
            }
        }
        fido_dev_close(device);
    }
    es256_pk_free(&public_key);
    fido_assert_free(&assertion);
    fido_dev_free(&device);
    return answer;
}

/* Selects how to register a device: with the PIN, or with the older protocol,
 * which only requires a touch even if the device has a PIN. */
static bool prepare_device(fido_dev_t *device, bool use_pin)
{
    int attempts = 0;

    if (use_pin) {
        return fido_dev_has_pin(device)
            && fido_dev_get_retry_count(device, &attempts) == FIDO_OK
            && attempts >= MIN_PIN_ATTEMPTS;
    }
    if ((fido_dev_flags(device) & FIDO_CAP_NMSG) == 0) {
        /* This only selects how we talk to the device. */
        fido_dev_force_u2f(device);
    }
    return true;
}

/* Creates a credential. It is not stored on the device. The PIN is sent at most
 * once. */
static enum guardian_security_result
make_credential(const char *path, const char *pin, struct guardian_key *key)
{
    unsigned char challenge[CHALLENGE_SIZE], user[CHALLENGE_SIZE];
    enum guardian_security_result outcome = GUARDIAN_SECURITY_FAILED;
    fido_dev_t *device = fido_dev_new();
    fido_cred_t *credential = fido_cred_new();

    if (device != NULL && credential != NULL
        && getentropy(challenge, sizeof challenge) == 0
        && getentropy(user, sizeof user) == 0
        && fido_dev_open(device, path) == FIDO_OK) {
        fido_dev_set_timeout(device, TOUCH_TIMEOUT_MS);
        if (prepare_device(device, pin != NULL)
            && fido_cred_set_type(credential, COSE_ES256) == FIDO_OK
            && fido_cred_set_clientdata(credential, challenge, sizeof challenge)
                == FIDO_OK
            && fido_cred_set_rp(credential, RELYING_PARTY, "Guardian")
                == FIDO_OK
            && fido_cred_set_user(credential, user, sizeof user, "guardian",
                                  NULL, NULL) == FIDO_OK
            && fido_cred_set_rk(credential, FIDO_OPT_FALSE) == FIDO_OK) {
            const int result = fido_dev_make_cred(device, credential, pin);
            if (result == FIDO_ERR_PIN_INVALID) {
                outcome = GUARDIAN_SECURITY_WRONG_PIN;
            } else if (result == FIDO_OK
                       && fido_cred_pubkey_len(credential)
                           == sizeof key->public_key
                       && fido_cred_id_len(credential) > 0
                       && fido_cred_id_len(credential)
                           <= GUARDIAN_MAX_CREDENTIAL_SIZE) {
                key->credential = g_bytes_new(fido_cred_id_ptr(credential),
                                              fido_cred_id_len(credential));
                memcpy(key->public_key, fido_cred_pubkey_ptr(credential),
                       sizeof key->public_key);
                key->pin = pin != NULL;
                outcome = GUARDIAN_SECURITY_REGISTERED;
            }
        }
        fido_dev_close(device);
    }
    fido_cred_free(&credential);
    fido_dev_free(&device);
    return outcome;
}

enum guardian_security_result
guardian_security_register(const char *path, bool simulated, const char *pin,
                           struct guardian_key *key)
{
    if (simulated) {
        char *text = NULL;
        gsize size = 0;
        if (pin != NULL && strcmp(pin, "1234") != 0) {
            return GUARDIAN_SECURITY_WRONG_PIN;
        }
        if (!g_file_get_contents(path, &text, &size, NULL) || size == 0
            || size > GUARDIAN_MAX_CREDENTIAL_SIZE) {
            g_free(text);
            return GUARDIAN_SECURITY_FAILED;
        }
        key->credential = g_bytes_new_take(text, size);
        key->pin = pin != NULL;
        return GUARDIAN_SECURITY_REGISTERED;
    }

    const enum guardian_security_result outcome =
        make_credential(path, pin, key);
    if (outcome != GUARDIAN_SECURITY_REGISTERED) {
        return outcome;
    }
    /* The key is of no use unless it can be recognized later. Older devices
     * then have to be touched each time they are inserted. */
    const enum answer answer = confirm(path, key, false);
    return answer == ANSWER_YES || answer == ANSWER_TOUCH_NEEDED
        ? GUARDIAN_SECURITY_REGISTERED : GUARDIAN_SECURITY_FAILED;
}

static void free_check(gpointer data)
{
    struct check *check = data;

    g_free(check->path);
    g_free(check->instance);
    g_ptr_array_unref(check->keys);
    g_free(check);
}

static bool device_has_pin(const char *path)
{
    fido_dev_t *device = fido_dev_new();
    bool has_pin = false;

    if (device != NULL && fido_dev_open(device, path) == FIDO_OK) {
        has_pin = fido_dev_has_pin(device);
        fido_dev_close(device);
    }
    fido_dev_free(&device);
    return has_pin;
}

static void run_check(GTask *task, gpointer source, gpointer data,
                      GCancellable *cancellable)
{
    struct check *check = data;
    enum answer answer = ANSWER_NO;

    (void)source;
    (void)cancellable;
    check->has_pin = check->simulated || device_has_pin(check->path);
    for (guint i = 0; i < check->keys->len && answer != ANSWER_YES; i++) {
        const struct guardian_key *key = g_ptr_array_index(check->keys, i);
        enum answer next = check->simulated
            ? confirm_simulated(check->path, key->credential)
            : confirm(check->path, key, false);
        if (next == ANSWER_TOUCH_NEEDED) {
            next = confirm(check->path, key, true);
        }
        if (next == ANSWER_YES) {
            g_strlcpy(check->found, key->id, sizeof check->found);
        }
        /* An error may hide the right key, so remember it. */
        if (next == ANSWER_YES || next == ANSWER_ERROR) {
            answer = next;
        }
    }
    g_task_return_int(task, (gssize)answer);
}

static void on_checked(GObject *source, GAsyncResult *result, gpointer data)
{
    const struct check *check = data;
    const gssize answer = g_task_propagate_int(G_TASK(result), NULL);
    struct guardian_security_device *device =
        guardian_security_find(check->devices, check->path);

    (void)source;
    /* The device may have been replaced by another one in the meantime. */
    if (device == NULL || device->state != GUARDIAN_SECURITY_BUSY
        || strcmp(device->instance, check->instance) != 0) {
        return;
    }
    check->devices->changed = true;
    device->has_pin = check->has_pin;
    if (answer == ANSWER_YES) {
        device->state = GUARDIAN_SECURITY_KNOWN;
        g_strlcpy(device->key_id, check->found, sizeof device->key_id);
    } else {
        device->state = answer == ANSWER_ERROR ? GUARDIAN_SECURITY_UNCHECKED
                                               : GUARDIAN_SECURITY_UNKNOWN;
    }
}

static void start_check(struct guardian_security_devices *devices,
                        struct guardian_security_device *device,
                        const struct guardian_keys *keys)
{
    struct check *check = g_new0(struct check, 1);

    check->devices = devices;
    check->path = g_strdup(device->path);
    check->instance = g_strdup(device->instance);
    check->simulated = devices->simulated != NULL;
    check->keys = guardian_keys_copy(keys);
    device->state = GUARDIAN_SECURITY_BUSY;

    GTask *task = g_task_new(NULL, NULL, on_checked, check);
    g_task_set_task_data(task, check, free_check);
    g_task_run_in_thread(task, run_check);
    g_object_unref(task);
}

/* The link in sysfs contains a number that is new for each insertion. */
static char *device_instance(const char *name)
{
    char *link = g_build_filename(DEVICE_CLASS, name, NULL);
    char *target = g_file_read_link(link, NULL);

    g_free(link);
    return target != NULL ? target : g_strdup("");
}

static char *describe_devices(const struct guardian_security_devices *devices)
{
    const bool simulated = devices->simulated != NULL;
    GString *text = g_string_new(NULL);
    GDir *entries =
        g_dir_open(simulated ? devices->simulated : DEVICE_CLASS, 0, NULL);
    const char *entry;

    while (entries != NULL && (entry = g_dir_read_name(entries)) != NULL) {
        char *instance = simulated ? g_strdup("") : device_instance(entry);
        g_string_append_printf(text, "%s %s\n", entry, instance);
        g_free(instance);
    }
    g_clear_pointer(&entries, g_dir_close);
    return g_string_free(text, FALSE);
}

static void list_simulated(GPtrArray *list, const char *directory)
{
    GDir *entries = g_dir_open(directory, 0, NULL);
    const char *entry;

    while (entries != NULL && (entry = g_dir_read_name(entries)) != NULL) {
        struct guardian_security_device *device =
            g_new0(struct guardian_security_device, 1);
        device->path = g_build_filename(directory, entry, NULL);
        device->instance = g_strdup("");
        device->label = guardian_clean_text(entry);
        device->detail = g_strdup("SIM");
        g_ptr_array_add(list, device);
    }
    g_clear_pointer(&entries, g_dir_close);
}

static void list_real(GPtrArray *list)
{
    fido_dev_info_t *found = fido_dev_info_new(MAX_DEVICES);
    size_t count = 0;

    if (found != NULL
        && fido_dev_info_manifest(found, MAX_DEVICES, &count) == FIDO_OK) {
        for (size_t i = 0; i < count; i++) {
            const fido_dev_info_t *info = fido_dev_info_ptr(found, i);
            struct guardian_security_device *device =
                g_new0(struct guardian_security_device, 1);
            char *name = g_path_get_basename(fido_dev_info_path(info));
            char *maker = guardian_clean_text(
                fido_dev_info_manufacturer_string(info));
            device->path = g_strdup(fido_dev_info_path(info));
            device->instance = device_instance(name);
            device->label =
                guardian_clean_text(fido_dev_info_product_string(info));
            device->detail = g_strdup_printf(
                "%s %04x:%04x", maker, (guint16)fido_dev_info_vendor(info),
                (guint16)fido_dev_info_product(info));
            g_ptr_array_add(list, device);
            g_free(maker);
            g_free(name);
        }
    }
    fido_dev_info_free(&found, MAX_DEVICES);
}

/* Makes the list anew, but keeps what is known about devices that have been
 * there all the time. Returns true if any device has come or gone. */
static bool rescan(struct guardian_security_devices *devices)
{
    GPtrArray *old = devices->list;
    guint kept = 0;

    devices->list = g_ptr_array_new_with_free_func(free_device);
    if (devices->simulated != NULL) {
        list_simulated(devices->list, devices->simulated);
    } else {
        list_real(devices->list);
    }
    for (guint i = 0; old != NULL && i < old->len; i++) {
        const struct guardian_security_device *before =
            g_ptr_array_index(old, i);
        struct guardian_security_device *now =
            guardian_security_find(devices, before->path);
        if (now != NULL && strcmp(now->instance, before->instance) == 0) {
            now->state = before->state;
            now->has_pin = before->has_pin;
            g_strlcpy(now->key_id, before->key_id, sizeof now->key_id);
            kept++;
        }
    }
    const bool changed =
        old == NULL || kept != old->len || kept != devices->list->len;
    g_clear_pointer(&old, g_ptr_array_unref);
    return changed;
}

bool guardian_security_update(struct guardian_security_devices *devices,
                              const struct guardian_keys *keys)
{
    char *now = describe_devices(devices);
    bool changed = devices->changed;

    devices->changed = false;
    if (devices->list == NULL || g_strcmp0(now, devices->seen) != 0) {
        devices->rescans_left = RESCANS;
    }
    g_free(devices->seen);
    devices->seen = now;
    if (devices->rescans_left > 0) {
        devices->rescans_left--;
        changed = rescan(devices) || changed;
    }
    for (guint i = 0; i < devices->list->len; i++) {
        struct guardian_security_device *device =
            g_ptr_array_index(devices->list, i);
        if (device->state == GUARDIAN_SECURITY_UNCHECKED) {
            start_check(devices, device, keys);
        }
    }
    return changed;
}

void guardian_security_free(struct guardian_security_devices *devices)
{
    g_clear_pointer(&devices->list, g_ptr_array_unref);
    g_clear_pointer(&devices->seen, g_free);
}

struct guardian_security_device *
guardian_security_find(const struct guardian_security_devices *devices,
                       const char *path)
{
    for (guint i = 0; devices->list != NULL && i < devices->list->len; i++) {
        struct guardian_security_device *device =
            g_ptr_array_index(devices->list, i);
        if (strcmp(device->path, path) == 0) {
            return device;
        }
    }
    return NULL;
}

void guardian_security_forget(struct guardian_security_devices *devices,
                              const char *key_id)
{
    for (guint i = 0; devices->list != NULL && i < devices->list->len; i++) {
        struct guardian_security_device *device =
            g_ptr_array_index(devices->list, i);
        if (device->state == GUARDIAN_SECURITY_KNOWN
            && strcmp(device->key_id, key_id) == 0) {
            device->state = GUARDIAN_SECURITY_UNKNOWN;
            devices->changed = true;
        }
    }
}

bool guardian_security_is_connected(
    const struct guardian_security_devices *devices, const char *key_id)
{
    for (guint i = 0; i < devices->list->len; i++) {
        const struct guardian_security_device *device =
            g_ptr_array_index(devices->list, i);
        if (device->state == GUARDIAN_SECURITY_KNOWN
            && strcmp(device->key_id, key_id) == 0) {
            return true;
        }
    }
    return false;
}
