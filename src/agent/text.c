/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "agent/text.h"

#include <stdbool.h>
#include <string.h>

#define BLANK " \t"
#define TAB_WIDTH 8

struct line {
    int indent;
    int dashes;       /* 1 or 2 if the line begins with a mark, otherwise 0. */
    const char *rest; /* What follows the indentation and the mark. */
};

/* A longer row of dashes is a drawing, and "--word" may be an option. */
static struct line read_line(const char *line)
{
    struct line result = {0};

    for (; *line == ' ' || *line == '\t'; line++) {
        result.indent += *line == '\t' ? TAB_WIDTH : 1;
    }
    const size_t dashes = strspn(line, "-");
    const size_t blanks = strspn(line + dashes, BLANK);

    result.rest = line;
    if ((dashes == 1 || dashes == 2) && blanks > 0
        && line[dashes + blanks] != '\0') {
        result.dashes = (int)dashes;
        result.rest = line + dashes + blanks;
    }
    return result;
}

static bool is_blank(const char *line)
{
    return line[strspn(line, BLANK)] == '\0';
}

/* Appends the words with a single space between them. */
static void append_words(GString *string, const char *line)
{
    char **words = g_strsplit_set(line, BLANK, -1);

    for (char **word = words; *word != NULL; word++) {
        if (**word != '\0') {
            g_string_append_printf(string, "%s%s", string->len > 0 ? " " : "",
                                   *word);
        }
    }
    g_strfreev(words);
}

/* Adds the text that has been collected, without blank lines around it. */
static bool flush_text(GVariantBuilder *parts, GString *text)
{
    const char *start = text->str + strspn(text->str, "\n");
    char *part = g_strchomp(g_strdup(start));
    const bool found = *part != '\0';

    if (found) {
        /* Tabs have no fixed width in the message. */
        g_variant_builder_add(parts, "(ss)", GUARDIAN_PART_TEXT,
                              g_strdelimit(part, "\t", ' '));
    }
    g_free(part);
    g_string_truncate(text, 0);
    return found;
}

/* Returns the line after the source that begins at the first line, or NULL if it
 * is not a source. It may continue on lines that are indented, and ends with a
 * blank line or with the text. */
static char **source_end(char **first, int dialog_indent)
{
    const struct line line = read_line(*first);
    char **end = first + 1;

    if (line.dashes != 2 || line.indent <= dialog_indent) {
        return NULL;
    }
    while (*end != NULL && !is_blank(*end)) {
        const struct line next = read_line(*end);
        if (next.indent == 0 || next.dashes != 0) {
            return NULL;
        }
        end++;
    }
    return line.indent > 0 || *end == NULL ? end : NULL;
}

/* Returns the indentation of the replies if the lines are a dialog. Otherwise -1,
 * which is less than any indentation. */
static int find_dialog(char **lines)
{
    int replies = 0;

    if (*lines == NULL || read_line(*lines).dashes == 0) {
        return -1;
    }
    const int indent = read_line(*lines).indent;
    for (char **line = lines; *line != NULL; line++) {
        const struct line current = read_line(*line);
        if (current.dashes != 0 && current.indent == indent) {
            replies++;
        }
    }
    return replies >= 2 ? indent : -1;
}

GVariant *guardian_text_parse(const char *text, const char *dash)
{
    GVariantBuilder parts;
    char *copy = g_strchomp(g_strdup(text));
    char **lines = g_strsplit(copy, "\n", -1);
    char **line = lines;
    GString *collected = g_string_new(NULL);

    g_variant_builder_init(&parts, G_VARIANT_TYPE("a(ss)"));
    while (*line != NULL && is_blank(*line)) {
        line++;
    }
    const int dialog_indent = find_dialog(line);
    while (*line != NULL) {
        const struct line current = read_line(*line);
        char **end = source_end(line, dialog_indent);

        if (end != NULL && flush_text(&parts, collected)) {
            GString *source = g_string_new(dash);
            append_words(source, current.rest);
            for (line++; line < end; line++) {
                append_words(source, *line);
            }
            g_variant_builder_add(&parts, "(ss)", GUARDIAN_PART_SOURCE,
                                  source->str);
            g_string_free(source, TRUE);
            continue;
        }
        if (current.dashes != 0 && current.indent == dialog_indent) {
            g_string_append_printf(collected, "%s %s\n", dash, current.rest);
        } else {
            g_string_append_printf(collected, "%s\n", *line);
        }
        line++;
    }
    flush_text(&parts, collected);
    g_string_free(collected, TRUE);
    g_strfreev(lines);
    g_free(copy);
    return g_variant_builder_end(&parts);
}
