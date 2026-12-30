/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "agent/text.h"
#include "check.h"

#include <stdbool.h>

/* The parts are written as "kind:text", with "|" between them. */
static bool gives(const char *text, const char *expected)
{
    GVariant *parts = g_variant_ref_sink(guardian_text_parse(text, "~"));
    GString *found = g_string_new(NULL);
    GVariantIter iterator;
    const char *kind = NULL, *part = NULL;

    g_variant_iter_init(&iterator, parts);
    while (g_variant_iter_next(&iterator, "(&s&s)", &kind, &part)) {
        g_string_append_printf(found, "%s%s:%s", found->len > 0 ? "|" : "", kind,
                               part);
    }
    const bool same = g_str_equal(found->str, expected);
    if (!same) {
        g_printerr("found: %s\n", found->str);
    }
    g_string_free(found, TRUE);
    g_variant_unref(parts);
    return same;
}

int main(void)
{
    /* One source. */
    CHECK(gives("One.\nTwo.\n\t\t-- Miller, in Repo Man",
                "text:One.\nTwo.|source:~ Miller, in Repo Man"));
    CHECK(gives("One.\n-- Miller", "text:One.|source:~ Miller"));
    CHECK(gives("One.\n\t-- Miller,\n\t   Repo  Man\n",
                "text:One.|source:~ Miller, Repo Man"));

    /* Several sources. */
    CHECK(gives("One.\n\t-- Ann\n\nTwo.\n\t-- Bo,\n\t   Rome",
                "text:One.|source:~ Ann|text:Two.|source:~ Bo, Rome"));

    /* Dialogs. */
    CHECK(gives("- One?\n- Two.", "text:~ One?\n~ Two."));
    CHECK(gives("-- One?\n-- Two.", "text:~ One?\n~ Two."));
    CHECK(gives("  -- One?\n  -- Two.", "text:~ One?\n~ Two."));
    CHECK(gives("- One,\n  more?\n- Two.\n\t\t-- Ann",
                "text:~ One,\n  more?\n~ Two.|source:~ Ann"));
    CHECK(gives("Q:\tOne?\nA:\tTwo.", "text:Q: One?\nA: Two."));

    /* Dashes that are neither. */
    CHECK(gives("- one;\n+ two;\n\t\t-- Ann", "text:- one;\n+ two;|source:~ Ann"));
    CHECK(gives("-- Ann", "text:-- Ann"));
    CHECK(gives("One\n-- two\nthree.", "text:One\n-- two\nthree."));
    CHECK(gives("One\n-- two.\n\t\t-- Ann", "text:One\n-- two.|source:~ Ann"));
    CHECK(gives("One:\n  - two\n  - three", "text:One:\n  - two\n  - three"));
    CHECK(gives("Try:\n --help", "text:Try:\n --help"));
    CHECK(gives("One.\n-----", "text:One.\n-----"));
    CHECK(gives("One.\n--", "text:One.\n--"));

    /* Nothing. */
    CHECK(gives("", ""));
    CHECK(gives(" \n\t\n", ""));
    return EXIT_SUCCESS;
}
