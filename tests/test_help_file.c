/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

/* A page of the help is only shown if it is as it was built. */

#include "app/help_file.h"
#include "check.h"

#include <glib/gstdio.h>
#include <unistd.h>

const struct guardian_help_checksum guardian_help_checksums[] = {{NULL, NULL}};

int main(void)
{
    char *directory = g_dir_make_tmp("guardian-help-XXXXXX", NULL);
    char *path = g_build_filename(directory, "page", NULL);
    char *link = g_build_filename(directory, "link", NULL);
    char *sum = g_compute_checksum_for_string(G_CHECKSUM_SHA256, "text", -1);
    const struct guardian_help_checksum page = {"page", sum};
    const struct guardian_help_checksum linked = {"link", sum};

    CHECK(guardian_help_read(directory, &page) == NULL);

    CHECK(g_file_set_contents(path, "text", -1, NULL));
    char *text = guardian_help_read(directory, &page);
    CHECK(g_strcmp0(text, "text") == 0);
    g_free(text);

    CHECK(symlink(path, link) == 0);
    CHECK(guardian_help_read(directory, &linked) == NULL);

    CHECK(g_file_set_contents(path, "test", -1, NULL));
    CHECK(guardian_help_read(directory, &page) == NULL);
    CHECK(g_file_set_contents(path, "text and more", -1, NULL));
    CHECK(guardian_help_read(directory, &page) == NULL);

    CHECK(guardian_help_load("Home") == NULL);

    g_unlink(link);
    g_unlink(path);
    g_rmdir(directory);
    g_free(sum);
    g_free(link);
    g_free(path);
    g_free(directory);
    return 0;
}
