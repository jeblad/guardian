/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "core/process.h"

#include <libintl.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define _(text) gettext(text)

int main(int argc, char **argv)
{
    /* Restrict the process before doing anything else. */
    const bool restricted = guardian_process_restrict();

    setlocale(LC_ALL, "");
    bindtextdomain(GUARDIAN_TEXT_DOMAIN, GUARDIAN_LOCALE_DIR);
    bind_textdomain_codeset(GUARDIAN_TEXT_DOMAIN, "UTF-8");
    textdomain(GUARDIAN_TEXT_DOMAIN);

    if (!restricted) {
        fputs(_("Could not restrict the process. Stopping.\n"), stderr);
        return EXIT_FAILURE;
    }

    if (argc == 2 && strcmp(argv[1], "--version") == 0) {
        printf("guardiand %s\n", GUARDIAN_VERSION);
        return EXIT_SUCCESS;
    }
    if (argc == 2 && strcmp(argv[1], "--help") == 0) {
        fputs(_("Usage: guardiand [--help | --version]\n"), stdout);
        return EXIT_SUCCESS;
    }
    if (argc > 1) {
        fputs(_("Unknown arguments. Try --help.\n"), stderr);
        return EXIT_FAILURE;
    }

    fputs(_("Guardian does not protect this machine yet.\n"), stderr);
    return EXIT_FAILURE;
}
