/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "check.h"
#include "daemon/settings.h"

#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void write_file(const char *text)
{
    FILE *file = fopen("settings", "w");

    CHECK(file != NULL && fputs(text, file) >= 0 && fclose(file) == 0);
    CHECK(chmod("settings", 0600) == 0);
}

int main(void)
{
    char directory[] = "settings-test-XXXXXX";
    char long_path[GUARDIAN_KEY_FILE_SIZE + 1];
    struct guardian_settings settings, loaded;
    struct stat info;

    CHECK(mkdtemp(directory) != NULL && chdir(directory) == 0);

    /* A missing file gives the defaults. */
    CHECK(guardian_settings_load("settings", &settings));
    CHECK(settings.enabled && settings.key_file[0] == '\0');
    CHECK(settings.grace_seconds == GUARDIAN_GRACE_DEFAULT);

    /* Invalid values are refused, and change nothing. */
    CHECK(!guardian_settings_set_grace(&settings, 0));
    CHECK(!guardian_settings_set_grace(&settings, GUARDIAN_GRACE_MAX + 1));
    CHECK(settings.grace_seconds == GUARDIAN_GRACE_DEFAULT);
    CHECK(!guardian_settings_set_key_file(&settings, "relative"));
    CHECK(!guardian_settings_set_key_file(&settings, "/a/../b"));
    CHECK(!guardian_settings_set_key_file(&settings, "/a/.."));
    CHECK(!guardian_settings_set_key_file(&settings, "/a\nb"));
    CHECK(!guardian_settings_set_key_file(&settings, "/\xff"));
    memset(long_path, 'a', sizeof long_path);
    long_path[0] = '/';
    long_path[sizeof long_path - 1] = '\0';
    CHECK(!guardian_settings_set_key_file(&settings, long_path));
    CHECK(settings.key_file[0] == '\0');

    /* Saved values come back, in a file that only the owner can access. */
    CHECK(guardian_settings_set_grace(&settings, 12));
    CHECK(guardian_settings_set_key_file(&settings, "/run/nøkkel ..x/k;=[a]"));
    settings.enabled = false;
    CHECK(guardian_settings_save("settings", &settings));
    CHECK(stat("settings", &info) == 0 && (info.st_mode & 0777) == 0600);
    CHECK(guardian_settings_load("settings", &loaded));
    CHECK(!loaded.enabled && loaded.grace_seconds == 12);
    CHECK(strcmp(loaded.key_file, settings.key_file) == 0);

    /* Others can access the file. */
    CHECK(chmod("settings", 0644) == 0);
    CHECK(!guardian_settings_load("settings", &loaded));

    /* Damaged or invalid contents. */
    write_file("");
    CHECK(!guardian_settings_load("settings", &loaded));
    write_file("nonsense");
    CHECK(!guardian_settings_load("settings", &loaded));
    write_file("[guardian]\nenabled=true\ngrace-seconds=7\n");
    CHECK(!guardian_settings_load("settings", &loaded));
    write_file("[guardian]\nenabled=true\ngrace-seconds=9999\nkey-file=\n");
    CHECK(!guardian_settings_load("settings", &loaded));
    write_file("[guardian]\nenabled=perhaps\ngrace-seconds=7\nkey-file=\n");
    CHECK(!guardian_settings_load("settings", &loaded));

    CHECK(unlink("settings") == 0);
    CHECK(chdir("..") == 0 && rmdir(directory) == 0);
    return EXIT_SUCCESS;
}
