/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_DAEMON_KEYS_H
#define GUARDIAN_DAEMON_KEYS_H

#include <glib.h>
#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>

#define GUARDIAN_KEY_ID_SIZE 17U /* 16 hexadecimal digits */
#define GUARDIAN_KEY_NAME_SIZE 129U
#define GUARDIAN_KEY_SERIAL_SIZE 65U
#define GUARDIAN_MAX_KEYS 32U

/* A registered memory key. */
struct guardian_key {
    char id[GUARDIAN_KEY_ID_SIZE];
    char name[GUARDIAN_KEY_NAME_SIZE];     /* Chosen by the user. */
    char serial[GUARDIAN_KEY_SERIAL_SIZE]; /* For information only. */
    int64_t last_used;                     /* Seconds since 1970. */

    /* Not stored. */
    bool connected;
    bool refused; /* The file on the stick was checked, and is not genuine. */
    char *path;   /* The file on the stick while connected. */
};

/* The registered keys. Each has two files in the directory: ID.conf describes
 * it, and ID.state holds the secrets. */
struct guardian_keys {
    char *directory;
    GPtrArray *list; /* struct guardian_key */
};

/* Loads the keys. Damaged entries are reported and left out. */
bool guardian_keys_load(struct guardian_keys *keys, const char *directory);
void guardian_keys_free(struct guardian_keys *keys);

struct guardian_key *guardian_keys_find(const struct guardian_keys *keys,
                                        const char *id);

/* A new key with a random ID. It is not registered until it is added. */
struct guardian_key *guardian_key_new(const char *name, const char *serial);
void guardian_key_free(struct guardian_key *key);
bool guardian_key_set_name(struct guardian_key *key, const char *name);

char *guardian_keys_state_path(const struct guardian_keys *keys,
                               const char *id);
char *guardian_key_file_name(const char *id);

bool guardian_keys_save(const struct guardian_keys *keys,
                        const struct guardian_key *key);
/* Saves the key and takes ownership of it, or returns false. */
bool guardian_keys_add(struct guardian_keys *keys, struct guardian_key *key);
/* Forgets the key. From then on, the stick is worthless as a key. */
bool guardian_keys_remove(struct guardian_keys *keys, struct guardian_key *key);

#endif
