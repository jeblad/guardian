/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "daemon/keys.h"

#include "daemon/files.h"

#include <errno.h>
#include <glib/gstdio.h>
#include <string.h>
#include <unistd.h>

#define GROUP "key"
#define MAX_TEXT 64U

static bool valid_id(const char *id)
{
    return strlen(id) == GUARDIAN_KEY_ID_SIZE - 1
        && strspn(id, "0123456789abcdef") == GUARDIAN_KEY_ID_SIZE - 1;
}

/* Text for display: not too long, valid UTF-8, and no control characters. */
static bool valid_text(const char *text, size_t size)
{
    if (strlen(text) >= size || !g_utf8_validate(text, -1, NULL)) {
        return false;
    }
    for (const char *c = text; *c != '\0'; c = g_utf8_next_char(c)) {
        if (g_unichar_iscntrl(g_utf8_get_char(c))) {
            return false;
        }
    }
    return true;
}

/* udev writes spaces as underscores. */
char *guardian_clean_text(const char *text)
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

bool guardian_key_set_name(struct guardian_key *key, const char *name)
{
    char *trimmed = g_strstrip(g_strdup(name));
    const bool ok = trimmed[0] != '\0' && valid_text(trimmed, sizeof key->name);

    if (ok) {
        g_strlcpy(key->name, trimmed, sizeof key->name);
    }
    g_free(trimmed);
    return ok;
}

bool guardian_key_set_device_id(struct guardian_key *key, const char *id)
{
    const bool ok = id[0] != '\0' && valid_text(id, sizeof key->device_id);

    if (ok) {
        g_strlcpy(key->device_id, id, sizeof key->device_id);
    }
    return ok;
}

struct guardian_key *guardian_key_new(const char *name, const char *detail)
{
    struct guardian_key *key = g_new0(struct guardian_key, 1);

    /* Only has to be unique; the secrets are in the state file. */
    g_snprintf(key->id, sizeof key->id, "%08x%08x", g_random_int(),
               g_random_int());
    if (!guardian_key_set_name(key, name)
        || !valid_text(detail, sizeof key->detail)) {
        guardian_key_free(key);
        return NULL;
    }
    g_strlcpy(key->detail, detail, sizeof key->detail);
    return key;
}

void guardian_key_free(struct guardian_key *key)
{
    g_clear_pointer(&key->credential, g_bytes_unref);
    g_free(key->path);
    g_free(key);
}

static void free_element(gpointer data)
{
    guardian_key_free(data);
}

static char *description_path(const struct guardian_keys *keys, const char *id)
{
    return g_strdup_printf("%s/%s.conf", keys->directory, id);
}

char *guardian_keys_state_path(const struct guardian_keys *keys, const char *id)
{
    return g_strdup_printf("%s/%s.state", keys->directory, id);
}

/* The ID is part of the name, so that a stick can be used with several
 * machines. */
char *guardian_key_file_name(const char *id)
{
    return g_strdup_printf("guardian-%s.key", id);
}

static bool load_pin(GKeyFile *file, struct guardian_key *key)
{
    gsize size = 0;
    bool ok = false;

    key->pin = g_key_file_get_boolean(file, GROUP, "pin", NULL);
    char *text = g_key_file_get_string(file, GROUP, "pin-salt", NULL);
    if (text == NULL) {
        return true;
    }
    guchar *salt = g_base64_decode(text, &size);
    const guint64 bits = g_key_file_get_uint64(file, GROUP, "pin-bits", NULL);
    if (size == sizeof key->pin_bits.salt && bits < 16) {
        memcpy(key->pin_bits.salt, salt, size);
        key->pin_bits.bits = (uint8_t)bits;
        key->has_pin_bits = true;
        ok = true;
    }
    g_free(salt);
    g_free(text);
    return ok;
}

static void save_pin(GKeyFile *file, const struct guardian_key *key)
{
    g_key_file_set_boolean(file, GROUP, "pin", key->pin);
    if (key->has_pin_bits) {
        char *salt =
            g_base64_encode(key->pin_bits.salt, sizeof key->pin_bits.salt);
        g_key_file_set_string(file, GROUP, "pin-salt", salt);
        g_key_file_set_uint64(file, GROUP, "pin-bits", key->pin_bits.bits);
        g_free(salt);
    }
}

/* What is needed to recognize a security key. */
static bool load_credential(GKeyFile *file, struct guardian_key *key)
{
    gsize id_size = 0, public_size = 0;
    char *id = g_key_file_get_string(file, GROUP, "credential", NULL);
    char *public_key = g_key_file_get_string(file, GROUP, "public-key", NULL);
    bool ok = false;

    if (id != NULL && public_key != NULL) {
        guchar *id_bytes = g_base64_decode(id, &id_size);
        guchar *public_bytes = g_base64_decode(public_key, &public_size);
        ok = id_size > 0 && id_size <= GUARDIAN_MAX_CREDENTIAL_SIZE
            && public_size == sizeof key->public_key;
        if (ok) {
            key->credential = g_bytes_new(id_bytes, id_size);
            memcpy(key->public_key, public_bytes, public_size);
            ok = load_pin(file, key);
        }
        g_free(id_bytes);
        g_free(public_bytes);
    }
    g_free(id);
    g_free(public_key);
    return ok;
}

static void save_credential(GKeyFile *file, const struct guardian_key *key)
{
    gsize size = 0;
    const guchar *bytes = g_bytes_get_data(key->credential, &size);
    char *id = g_base64_encode(bytes, size);
    char *public_key =
        g_base64_encode(key->public_key, sizeof key->public_key);

    g_key_file_set_string(file, GROUP, "credential", id);
    g_key_file_set_string(file, GROUP, "public-key", public_key);
    save_pin(file, key);
    g_free(id);
    g_free(public_key);
}

static bool load_device_id(GKeyFile *file, struct guardian_key *key)
{
    char *id = g_key_file_get_string(file, GROUP, "device-id", NULL);
    const bool ok = id != NULL && guardian_key_set_device_id(key, id);

    g_free(id);
    return ok;
}

/* Reads what only one kind of key has. */
static bool load_kind(enum guardian_key_kind kind, GKeyFile *file,
                      struct guardian_key *key)
{
    switch (kind) {
    case GUARDIAN_MEMORY_KEY:
        key->only_key = g_key_file_get_boolean(file, GROUP, "only-key", NULL);
        return true;
    case GUARDIAN_SECURITY_KEY:
        return load_credential(file, key);
    case GUARDIAN_PERIPHERAL:
        return load_device_id(file, key);
    }
    return false;
}

static struct guardian_key *load_key(const struct guardian_keys *keys,
                                     const char *id)
{
    struct guardian_key *key = NULL;
    gboolean missing = FALSE;
    char *path = description_path(keys, id);
    GKeyFile *file = guardian_load_private(path, &missing);

    if (file != NULL) {
        char *name = g_key_file_get_string(file, GROUP, "name", NULL);
        char *detail = g_key_file_get_string(file, GROUP, "detail", NULL);
        if (name != NULL && detail != NULL) {
            key = guardian_key_new(name, detail);
        }
        if (key != NULL && !load_kind(keys->kind, file, key)) {
            g_clear_pointer(&key, guardian_key_free);
        }
        if (key != NULL) {
            g_strlcpy(key->id, id, sizeof key->id);
            key->last_used =
                g_key_file_get_int64(file, GROUP, "last-used", NULL);
        }
        g_free(name);
        g_free(detail);
        g_key_file_free(file);
    }
    g_free(path);
    return key;
}

static int compare_names(gconstpointer a, gconstpointer b)
{
    const struct guardian_key *const *first = a;
    const struct guardian_key *const *second = b;
    const int order = g_utf8_collate((*first)->name, (*second)->name);

    return order != 0 ? order : strcmp((*first)->id, (*second)->id);
}

bool guardian_keys_load(struct guardian_keys *keys, enum guardian_key_kind kind,
                        const char *directory)
{
    keys->kind = kind;
    keys->directory = g_strdup(directory);
    keys->list = g_ptr_array_new_with_free_func(free_element);
    if (g_mkdir(directory, 0700) != 0 && errno != EEXIST) {
        return false;
    }
    GDir *entries = g_dir_open(directory, 0, NULL);
    if (entries == NULL) {
        return false;
    }
    const char *entry;
    while ((entry = g_dir_read_name(entries)) != NULL
           && keys->list->len < GUARDIAN_MAX_KEYS) {
        if (!g_str_has_suffix(entry, ".conf")) {
            continue;
        }
        char *id = g_strndup(entry, strlen(entry) - strlen(".conf"));
        struct guardian_key *key = valid_id(id) ? load_key(keys, id) : NULL;
        if (key != NULL) {
            g_ptr_array_add(keys->list, key);
        } else {
            g_printerr("%s/%s: damaged, ignored\n", directory, entry);
        }
        g_free(id);
    }
    g_dir_close(entries);
    g_ptr_array_sort(keys->list, compare_names);
    return true;
}

void guardian_keys_free(struct guardian_keys *keys)
{
    g_clear_pointer(&keys->list, g_ptr_array_unref);
    g_clear_pointer(&keys->directory, g_free);
}

static gpointer copy_key(gconstpointer data, gpointer unused)
{
    const struct guardian_key *key = data;
    struct guardian_key *copy = g_memdup2(key, sizeof *key);

    (void)unused;
    copy->path = g_strdup(key->path);
    if (copy->credential != NULL) {
        g_bytes_ref(copy->credential);
    }
    return copy;
}

GPtrArray *guardian_keys_copy(const struct guardian_keys *keys)
{
    GPtrArray *copy = g_ptr_array_copy(keys->list, copy_key, NULL);

    g_ptr_array_set_free_func(copy, free_element);
    return copy;
}

struct guardian_key *guardian_keys_find(const struct guardian_keys *keys,
                                        const char *id)
{
    for (guint i = 0; i < keys->list->len; i++) {
        struct guardian_key *key = g_ptr_array_index(keys->list, i);
        if (strcmp(key->id, id) == 0) {
            return key;
        }
    }
    return NULL;
}

bool guardian_keys_save(const struct guardian_keys *keys,
                        const struct guardian_key *key)
{
    GKeyFile *file = g_key_file_new();
    char *path = description_path(keys, key->id);

    g_key_file_set_string(file, GROUP, "name", key->name);
    g_key_file_set_string(file, GROUP, "detail", key->detail);
    g_key_file_set_int64(file, GROUP, "last-used", key->last_used);
    if (keys->kind == GUARDIAN_SECURITY_KEY) {
        save_credential(file, key);
    } else if (keys->kind == GUARDIAN_PERIPHERAL) {
        g_key_file_set_string(file, GROUP, "device-id", key->device_id);
    } else {
        g_key_file_set_boolean(file, GROUP, "only-key", key->only_key);
    }
    const bool ok = guardian_save_private(path, file);
    g_free(path);
    g_key_file_free(file);
    return ok;
}

bool guardian_keys_add(struct guardian_keys *keys, struct guardian_key *key)
{
    if (keys->list->len >= GUARDIAN_MAX_KEYS || !guardian_keys_save(keys, key)) {
        return false;
    }
    g_ptr_array_add(keys->list, key);
    g_ptr_array_sort(keys->list, compare_names);
    return true;
}

bool guardian_keys_remove(struct guardian_keys *keys, struct guardian_key *key)
{
    char *state = guardian_keys_state_path(keys, key->id);
    char *description = description_path(keys, key->id);
    /* The secrets first: without them, the key is never accepted again. */
    bool ok = unlink(state) == 0 || errno == ENOENT;

    ok = ok && (unlink(description) == 0 || errno == ENOENT);
    if (ok) {
        g_ptr_array_remove(keys->list, key);
    }
    g_free(state);
    g_free(description);
    return ok;
}
