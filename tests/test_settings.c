/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "check.h"
#include "daemon/settings.h"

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
    struct guardian_settings settings, loaded;
    struct stat info;

    CHECK(mkdtemp(directory) != NULL && chdir(directory) == 0);

    /* A missing file gives the defaults. */
    CHECK(guardian_settings_load("settings", &settings));
    CHECK(settings.memory_keys && settings.security_keys);
    CHECK(settings.hard_lock_seconds == GUARDIAN_HARD_LOCK_DEFAULT);

    /* Invalid values are refused, and change nothing. */
    CHECK(!guardian_settings_set_hard_lock_seconds(&settings, 0));
    CHECK(!guardian_settings_set_hard_lock_seconds(&settings,
                                                  GUARDIAN_HARD_LOCK_MAX + 1));
    CHECK(settings.hard_lock_seconds == GUARDIAN_HARD_LOCK_DEFAULT);

    /* Saved values come back, in a file that only the owner can access. */
    CHECK(guardian_settings_set_hard_lock_seconds(&settings, 12));
    settings.memory_keys = false;
    CHECK(guardian_settings_save("settings", &settings));
    CHECK(stat("settings", &info) == 0 && (info.st_mode & 0777) == 0600);
    CHECK(guardian_settings_load("settings", &loaded));
    CHECK(!loaded.memory_keys && loaded.security_keys);
    CHECK(loaded.hard_lock_seconds == 12);

    /* Others can access the file. */
    CHECK(chmod("settings", 0644) == 0);
    CHECK(!guardian_settings_load("settings", &loaded));

    /* Damaged or invalid contents. */
    write_file("");
    CHECK(!guardian_settings_load("settings", &loaded));
    write_file("nonsense");
    CHECK(!guardian_settings_load("settings", &loaded));
    write_file("[guardian]\nmemory-keys=true\n");
    CHECK(!guardian_settings_load("settings", &loaded));
    write_file("[guardian]\nmemory-keys=true\nhard-lock-seconds=9999\n");
    CHECK(!guardian_settings_load("settings", &loaded));
    write_file("[guardian]\nmemory-keys=perhaps\nhard-lock-seconds=7\n");
    CHECK(!guardian_settings_load("settings", &loaded));

    write_file("[guardian]\nhard-lock-seconds=7\npassword-length=4\n");
    CHECK(!guardian_settings_load("settings", &loaded));

    /* The limit for a PIN, where 0 means that it is not known. */
    CHECK(!guardian_settings_set_password_length(&settings, 4));
    CHECK(!guardian_settings_set_password_length(&settings, 65));
    CHECK(guardian_settings_set_password_length(&settings, 0));
    settings.pin_bits = true;
    CHECK(unlink("settings") == 0 && guardian_settings_save("settings", &settings));
    CHECK(guardian_settings_load("settings", &loaded));
    CHECK(loaded.password_length == 0 && loaded.pin_bits);

    /* A file from before security keys existed. */
    write_file("[guardian]\nmemory-keys=false\nhard-lock-seconds=7\n");
    CHECK(guardian_settings_load("settings", &loaded));
    CHECK(!loaded.memory_keys && loaded.security_keys);

    CHECK(unlink("settings") == 0);
    CHECK(chdir("..") == 0 && rmdir(directory) == 0);
    return EXIT_SUCCESS;
}
