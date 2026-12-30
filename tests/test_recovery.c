/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "check.h"
#include "daemon/recovery.h"

#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int main(void)
{
    char directory[] = "recovery-test-XXXXXX";
    char first[GUARDIAN_RECOVERY_CODE_SIZE], second[GUARDIAN_RECOVERY_CODE_SIZE];
    char other[2 * GUARDIAN_RECOVERY_CODE_SIZE];
    struct guardian_recovery recovery, loaded;
    struct stat info;

    CHECK(mkdtemp(directory) != NULL && chdir(directory) == 0);

    /* Without a code, nothing is accepted. */
    CHECK(guardian_recovery_load("recovery", &recovery));
    CHECK(recovery.created == 0);
    CHECK(!guardian_recovery_verify(&recovery, ""));
    CHECK(!guardian_recovery_confirm(&recovery, "recovery", ""));

    /* A pending code is not valid, and a wrong one does not confirm it. */
    CHECK(guardian_recovery_renew(&recovery, first));
    CHECK(strlen(first) == GUARDIAN_RECOVERY_CODE_SIZE - 1);
    CHECK(!guardian_recovery_verify(&recovery, first));
    strcpy(other, first);
    other[0] = first[0] == 'A' ? 'B' : 'A';
    CHECK(!guardian_recovery_confirm(&recovery, "recovery", other));
    CHECK(access("recovery", F_OK) != 0);
    CHECK(guardian_recovery_confirm(&recovery, "recovery", first));
    CHECK(guardian_recovery_verify(&recovery, first));
    CHECK(!guardian_recovery_verify(&recovery, other));
    CHECK(stat("recovery", &info) == 0 && (info.st_mode & 0777) == 0600);

    /* Lower case, spaces and confused characters are tolerated. */
    size_t length = 0;
    for (const char *next = first; *next != '\0'; next++) {
        other[length++] = *next == '-' ? ' '
            : *next == '0' ? 'o' : *next == '1' ? 'l' : g_ascii_tolower(*next);
    }
    other[length] = '\0';
    CHECK(guardian_recovery_verify(&recovery, other));
    strcpy(other + length, "a");
    CHECK(!guardian_recovery_verify(&recovery, other));

    /* The old code is valid until the new one is confirmed. */
    CHECK(guardian_recovery_renew(&recovery, second));
    CHECK(strcmp(first, second) != 0);
    CHECK(guardian_recovery_verify(&recovery, first));
    CHECK(guardian_recovery_confirm(&recovery, "recovery", second));
    CHECK(!guardian_recovery_verify(&recovery, first));
    CHECK(!guardian_recovery_confirm(&recovery, "recovery", second));

    /* The code survives a restart. */
    CHECK(guardian_recovery_load("recovery", &loaded));
    CHECK(loaded.created == recovery.created);
    CHECK(guardian_recovery_verify(&loaded, second));

    /* Damaged, or accessible to others. */
    CHECK(chmod("recovery", 0644) == 0);
    CHECK(!guardian_recovery_load("recovery", &loaded));
    CHECK(chmod("recovery", 0600) == 0);
    FILE *file = fopen("recovery", "w");
    CHECK(file != NULL && fputs("[recovery]\ncreated=1\n", file) >= 0
          && fclose(file) == 0);
    CHECK(!guardian_recovery_load("recovery", &loaded));
    CHECK(!guardian_recovery_verify(&loaded, second));

    CHECK(unlink("recovery") == 0);
    CHECK(chdir("..") == 0 && rmdir(directory) == 0);
    return EXIT_SUCCESS;
}
