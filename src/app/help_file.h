/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_APP_HELP_FILE_H
#define GUARDIAN_APP_HELP_FILE_H

#include <glib.h>

/* The files of the help, such as "en/Home.help", and their SHA-256. Made by the
 * build. The last entry is empty. */
struct guardian_help_checksum {
    const char *file;
    const char *sha256;
};
extern const struct guardian_help_checksum guardian_help_checksums[];

/* Reads a file in the directory. Returns NULL unless its contents are the same
 * as when the program was built. */
char *guardian_help_read(const char *directory,
                         const struct guardian_help_checksum *checksum);

/* The page in the language of the user, or in English. Returns NULL if there is
 * no such page, or if its file is missing or has been changed. */
char *guardian_help_load(const char *page);

#endif
