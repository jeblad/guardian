/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

/* A tool for trying out memory sticks as keys during development. */

#include "core/process.h"
#include "token/token.h"

#include <libintl.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define _(text) gettext(text)

/* 64 MiB */
#define DEFAULT_BLOCKS 16384U

static int report(enum guardian_token_result result)
{
    switch (result) {
    case GUARDIAN_TOKEN_ACCEPTED:
        puts(_("The key was accepted."));
        return EXIT_SUCCESS;
    case GUARDIAN_TOKEN_STALE:
        fputs(_("The key is outdated. A copy of it may have been used.\n"),
              stderr);
        return EXIT_FAILURE;
    case GUARDIAN_TOKEN_REJECTED:
        fputs(_("This is not the enrolled key.\n"), stderr);
        return EXIT_FAILURE;
    case GUARDIAN_TOKEN_ERROR:
        break;
    }
    fputs(_("The key could not be read or updated.\n"), stderr);
    return EXIT_FAILURE;
}

int main(int argc, char **argv)
{
    const bool ready = guardian_process_restrict() && guardian_token_init();

    setlocale(LC_ALL, "");
    bindtextdomain(GUARDIAN_TEXT_DOMAIN, GUARDIAN_LOCALE_DIR);
    bind_textdomain_codeset(GUARDIAN_TEXT_DOMAIN, "UTF-8");
    textdomain(GUARDIAN_TEXT_DOMAIN);

    if (!ready) {
        fputs(_("Could not restrict the process. Stopping.\n"), stderr);
        return EXIT_FAILURE;
    }
    if (argc == 4 && strcmp(argv[1], "enroll") == 0) {
        if (guardian_token_enroll(argv[2], argv[3], DEFAULT_BLOCKS)) {
            puts(_("The key was enrolled."));
            return EXIT_SUCCESS;
        }
        fputs(_("The key could not be enrolled. Neither file may exist "
                "beforehand.\n"), stderr);
        return EXIT_FAILURE;
    }
    if (argc == 4 && strcmp(argv[1], "verify") == 0) {
        return report(guardian_token_verify(argv[2], argv[3]));
    }
    if (argc == 4 && strcmp(argv[1], "rotate") == 0) {
        return report(guardian_token_rotate(argv[2], argv[3]));
    }
    fputs(_("Usage: guardian-token enroll|verify|rotate KEY-FILE STATE-FILE\n"),
          stderr);
    return EXIT_FAILURE;
}
