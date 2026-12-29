/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "daemon/keys.h"

#include "daemon/files.h"

#include <errno.h>
#include <glib/gstdio.h>
#include <string.h>
#include <unistd.h>

#define GROUP "memory-key"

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

struct guardian_key *guardian_key_new(const char *name, const char *serial)
{
    struct guardian_key *key = g_new0(struct guardian_key, 1);

    /* Only has to be unique; the secrets are in the state file. */
    g_snprintf(key->id, sizeof key->id, "%08x%08x", g_random_int(),
               g_random_int());
    if (!guardian_key_set_name(key, name)
        || !valid_text(serial, sizeof key->serial)) {
        guardian_key_free(key);
        return NULL;
    }
    g_strlcpy(key->serial, serial, sizeof key->serial);
    return key;
}

void guardian_key_free(struct guardian_key *key)
{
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

static struct guardian_key *load_key(const struct guardian_keys *keys,
                                     const char *id)
{
    struct guardian_key *key = NULL;
    gboolean missing = FALSE;
    char *path = description_path(keys, id);
    GKeyFile *file = guardian_load_private(path, &missing);

    if (file != NULL) {
        char *name = g_key_file_get_string(file, GROUP, "name", NULL);
        char *serial = g_key_file_get_string(file, GROUP, "serial", NULL);
        if (name != NULL && serial != NULL) {
            key = guardian_key_new(name, serial);
        }
        if (key != NULL) {
            g_strlcpy(key->id, id, sizeof key->id);
            key->last_used =
                g_key_file_get_int64(file, GROUP, "last-used", NULL);
        }
        g_free(name);
        g_free(serial);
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

bool guardian_keys_load(struct guardian_keys *keys, const char *directory)
{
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
    g_key_file_set_string(file, GROUP, "serial", key->serial);
    g_key_file_set_int64(file, GROUP, "last-used", key->last_used);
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
