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
    CHECK(guardian_wait_seconds(&settings.hard_lock) == GUARDIAN_HARD_LOCK_DEFAULT);
    CHECK(settings.switches.enabled);

    /* Invalid values are refused, and change nothing. */
    CHECK(!guardian_settings_set_hard_lock_normal(&settings, 0));
    CHECK(!guardian_settings_set_hard_lock_normal(&settings,
                                                 GUARDIAN_HARD_LOCK_MAX + 1));
    CHECK(guardian_wait_seconds(&settings.hard_lock) == GUARDIAN_HARD_LOCK_DEFAULT);

    /* Saved values come back, in a file that only the owner can access. */
    CHECK(guardian_settings_set_hard_lock_normal(&settings, 12));
    CHECK(!guardian_wait_set_pace(&settings.hard_lock, "quick"));
    CHECK(guardian_wait_set_pace(&settings.hard_lock, "slow"));
    CHECK(guardian_settings_save("settings", &settings));
    CHECK(stat("settings", &info) == 0 && (info.st_mode & 0777) == 0600);
    CHECK(guardian_settings_load("settings", &loaded));
    CHECK(loaded.hard_lock.normal == 12);
    CHECK(guardian_wait_seconds(&loaded.hard_lock) == 24);
    CHECK(loaded.answer.pace == GUARDIAN_NORMAL);

    /* Others can access the file. */
    CHECK(chmod("settings", 0644) == 0);
    CHECK(!guardian_settings_load("settings", &loaded));

    /* Damaged or invalid contents. */
    write_file("");
    CHECK(!guardian_settings_load("settings", &loaded));
    write_file("nonsense");
    CHECK(!guardian_settings_load("settings", &loaded));
    write_file("[guardian]\nhard-lock=quick\n");
    CHECK(!guardian_settings_load("settings", &loaded));
    write_file("[guardian]\npin-bits=true\nhard-lock-normal=9999\n");
    CHECK(!guardian_settings_load("settings", &loaded));
    write_file("[guardian]\npin-bits=perhaps\nhard-lock-normal=7\n");
    CHECK(!guardian_settings_load("settings", &loaded));

    write_file("[guardian]\nhard-lock-normal=7\nanswer-normal=4\n");
    CHECK(!guardian_settings_load("settings", &loaded));

    /* The limit for a PIN, where 0 means that it is not known. */
    CHECK(!guardian_settings_set_password_length(&settings, 4));
    CHECK(!guardian_settings_set_password_length(&settings, 65));
    CHECK(guardian_settings_set_password_length(&settings, 0));
    settings.pin_bits = true;
    CHECK(unlink("settings") == 0 && guardian_settings_save("settings", &settings));
    CHECK(guardian_settings_load("settings", &loaded));
    CHECK(loaded.password_length == 0 && loaded.pin_bits);

    /* Settings from earlier versions are ignored. */
    write_file("[guardian]\nmemory-keys=false\nhard-lock-seconds=9\n");
    CHECK(guardian_settings_load("settings", &loaded));
    CHECK(loaded.hard_lock.normal == GUARDIAN_HARD_LOCK_DEFAULT
          && !loaded.pin_bits);

    CHECK(unlink("settings") == 0);
    CHECK(chdir("..") == 0 && rmdir(directory) == 0);
    return EXIT_SUCCESS;
}
