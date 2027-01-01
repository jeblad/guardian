/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_DAEMON_KEYS_H
#define GUARDIAN_DAEMON_KEYS_H

#include <glib.h>
#include <stdbool.h>
#include <stdint.h>
#include <sys/types.h>

#include "daemon/pin.h"

#define GUARDIAN_KEY_ID_SIZE 17U /* 16 hexadecimal digits */
#define GUARDIAN_KEY_NAME_SIZE 129U
#define GUARDIAN_KEY_DETAIL_SIZE 97U
#define GUARDIAN_DEVICE_ID_SIZE 161U
#define GUARDIAN_MAX_KEYS 32U
#define GUARDIAN_MAX_CREDENTIAL_SIZE 1024U
#define GUARDIAN_PUBLIC_KEY_SIZE 64U

enum guardian_key_kind {
    GUARDIAN_MEMORY_KEY,  /* A memory stick with a secret file. */
    GUARDIAN_SECURITY_KEY, /* A FIDO2 device. */
    /* Not a key but a camera, keyboard or mouse. They are registered in the same
     * way, and never count as keys. */
    GUARDIAN_PERIPHERAL
};

/* A registered key. */
struct guardian_key {
    char id[GUARDIAN_KEY_ID_SIZE];
    char name[GUARDIAN_KEY_NAME_SIZE];     /* Chosen by the user. */
    char detail[GUARDIAN_KEY_DETAIL_SIZE]; /* Identifies the device, for
                                            * information only. */
    int64_t last_used;                     /* Seconds since 1970. */

    /* Memory keys only: the stick has no other use, so it is ejected as soon as
     * it has been checked, and can be pulled out at any time. */
    bool only_key;

    /* Security keys only. Neither is secret. */
    GBytes *credential;
    uint8_t public_key[GUARDIAN_PUBLIC_KEY_SIZE];
    bool pin; /* The PIN was used when the key was registered. */
    /* How to recognize the PIN: by the check bits, or by being short. */
    bool has_pin_bits;
    struct guardian_pin_bits pin_bits;

    /* Peripherals only: recognizes the device. */
    char device_id[GUARDIAN_DEVICE_ID_SIZE];

    /* Not stored. */
    bool connected;
    /* Memory keys only: the file was checked and is not genuine, and where the
     * file is while the key is connected. */
    bool refused;
    char *path;
    /* Memory keys only: the device that the file was found on. If the key is
     * held, it counts as connected until the device is gone, whether or not the
     * file system is mounted. */
    dev_t device;
    uint64_t sequence;
    bool held;
    unsigned ejects_left;
};

/* The registered keys of one kind. Each has a file ID.conf in the directory. A
 * memory key also has a file ID.state with the secrets. */
struct guardian_keys {
    enum guardian_key_kind kind;
    char *directory;
    GPtrArray *list; /* struct guardian_key */
};

/* Loads the keys. Damaged entries are reported and left out. */
bool guardian_keys_load(struct guardian_keys *keys, enum guardian_key_kind kind,
                        const char *directory);
/* An independent copy of the list, for use in a thread. */
GPtrArray *guardian_keys_copy(const struct guardian_keys *keys);
void guardian_keys_free(struct guardian_keys *keys);

struct guardian_key *guardian_keys_find(const struct guardian_keys *keys,
                                        const char *id);

/* A new key with a random ID. It is not registered until it is added. */
struct guardian_key *guardian_key_new(const char *name, const char *detail);
void guardian_key_free(struct guardian_key *key);
/* Makes a text from a device safe to show: valid UTF-8, no control characters,
 * limited length. */
char *guardian_clean_text(const char *text);
bool guardian_key_set_name(struct guardian_key *key, const char *name);
bool guardian_key_set_device_id(struct guardian_key *key, const char *id);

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
