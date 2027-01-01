/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

/* Turns the pages of the wiki into the help of the settings application. Run
 * by the build only, never installed. The application therefore never reads
 * Markdown.
 *
 * Adapted from the same tool in gAudit (https://github.com/jeblad/gaudit).
 *
 * Supported: headings (## and ###), paragraphs, lists in two levels, code,
 * bold, italics, [[Label|Page]], [[label|Glossary#key]] and links with http or
 * https. Anything else, and every link to something that does not exist, stops
 * the build. The wiki can be edited by others, so nothing is passed on without
 * being understood.
 *
 * Each page becomes a file, LANGUAGE/NAME.help, which is installed beside the
 * program. The checksums of the files are compiled into the program, which
 * therefore never shows a page that has been changed since it was built.
 *
 * A file has one line for each item, with fields separated by tabs:
 *   term KEY TITLE TEXT                 (first in the glossary)
 *   h2|h3|p|li|ol|code DEPTH NUMBER TEXT
 * All texts are Pango markup. */

#include <glib.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GLOSSARY "Glossary"
#define NAME_MAX_LENGTH 80
/* Stands before the key of a term in the text while it is processed. */
#define TERM_MARK '\001'

struct term {
    char *title;
    char *text;
};

struct help {
    GPtrArray *names;  /* Of the pages, sorted. */
    GHashTable *texts; /* Name of the page to its text. */
    GHashTable *terms; /* Key to struct term. */
    GString *output;    /* The page being written. */
    GString *checksums; /* C source. */
    const char *directory;
    const char *language;
    const char *page; /* The page being processed. */
    unsigned errors;
};

/* Receives one block of a page. The text is still Markdown, except in code. */
typedef void (*block_handler)(struct help *help, const char *kind, int depth,
                              int number, const char *text, void *data);

static void G_GNUC_PRINTF(2, 3)
    report(struct help *help, const char *format, ...)
{
    va_list arguments;

    va_start(arguments, format);
    char *message = g_strdup_vprintf(format, arguments);
    va_end(arguments);
    fprintf(stderr, "%s.md: %s\n", help->page, message);
    g_free(message);
    help->errors++;
}

static bool is_name(const char *text)
{
    const size_t length = strlen(text);

    return length > 0 && length <= NAME_MAX_LENGTH && text[0] != '-'
        && strspn(text, G_CSET_A_2_Z G_CSET_a_2_z G_CSET_DIGITS "-") == length;
}

static void term_free(void *data)
{
    struct term *term = data;

    g_free(term->title);
    g_free(term->text);
    g_free(term);
}

/* ---- Text within a block ---- */

static void add_wiki_link(struct help *help, GString *out, const char *link,
                          size_t length)
{
    char *whole = g_strndup(link, length);
    char *bar = strchr(whole, '|');
    char *target = g_strdup(bar != NULL ? bar + 1 : whole);
    if (bar != NULL) {
        *bar = '\0';
    }
    char *label = g_markup_escape_text(whole, -1);
    char *key = strchr(target, '#');
    if (key != NULL) {
        *key++ = '\0';
    }
    g_strdelimit(target, " ", '-');

    const struct term *term =
        key != NULL ? g_hash_table_lookup(help->terms, key) : NULL;
    if (!g_hash_table_contains(help->texts, target)) {
        report(help, "link to a page that does not exist: %s", target);
    } else if (key == NULL) {
        g_string_append_printf(out, "<a href=\"page:%s\">%s</a>", target, label);
    } else if (!g_str_equal(target, GLOSSARY) || term == NULL) {
        report(help, "link to a term that does not exist: %s#%s", target, key);
    } else {
        /* The title is shown when the pointer is over the link, and is markup
         * by itself, so it is escaped once more. */
        char *title = g_markup_escape_text(term->text, -1);
        g_string_append_printf(out, "<a href=\"term:%s\" title=\"%s\">%s</a>",
                               key, title, label);
        g_free(title);
    }
    g_free(label);
    g_free(target);
    g_free(whole);
}

static void add_web_link(struct help *help, GString *out, const char *label,
                         size_t label_length, const char *address,
                         size_t address_length)
{
    char *url = g_strndup(address, address_length);
    GUri *uri = g_uri_parse(url, G_URI_FLAGS_NONE, NULL);
    const char *scheme = uri != NULL ? g_uri_get_scheme(uri) : "";

    if (!g_str_equal(scheme, "https") && !g_str_equal(scheme, "http")) {
        report(help, "link that is not http or https: %s", url);
    } else {
        char *text = g_markup_escape_text(label, (gssize)label_length);
        char *href = g_markup_escape_text(url, -1);
        char *title = g_markup_escape_text(href, -1);
        g_string_append_printf(out, "<a href=\"%s\" title=\"%s\">%s</a>", href,
                               title, text);
        g_free(title);
        g_free(href);
        g_free(text);
    }
    g_clear_pointer(&uri, g_uri_unref);
    g_free(url);
}

/* Handles a link at the start of text, and returns its length, or 0 if there
 * is none. */
static size_t add_link(struct help *help, GString *out, const char *text)
{
    if (g_str_has_prefix(text, "[[")) {
        const char *end = strstr(text, "]]");
        if (end == NULL) {
            report(help, "link that does not end: %s", text);
            return strlen(text);
        }
        add_wiki_link(help, out, text + 2, (size_t)(end - text) - 2);
        return (size_t)(end - text) + 2;
    }
    const char *middle = strstr(text, "](");
    const char *end = middle != NULL ? strchr(middle, ')') : NULL;
    if (end == NULL || memchr(text + 1, '[', (size_t)(middle - text) - 1)) {
        return 0;
    }
    add_web_link(help, out, text + 1, (size_t)(middle - text) - 1, middle + 2,
                 (size_t)(end - middle) - 2);
    return (size_t)(end - text) + 1;
}

static void add_escaped(GString *out, const char *text, size_t length)
{
    char *escaped = g_markup_escape_text(text, (gssize)length);

    g_string_append(out, escaped);
    g_free(escaped);
}

static bool is_well_formed(const char *markup)
{
    static const GMarkupParser nothing = {0};
    GMarkupParseContext *context =
        g_markup_parse_context_new(&nothing, G_MARKUP_DEFAULT_FLAGS, NULL, NULL);
    const bool ok = g_markup_parse_context_parse(context, "<t>", -1, NULL)
        && g_markup_parse_context_parse(context, markup, -1, NULL)
        && g_markup_parse_context_parse(context, "</t>", -1, NULL)
        && g_markup_parse_context_end_parse(context, NULL);

    g_markup_parse_context_free(context);
    return ok;
}

static char *to_markup(struct help *help, const char *text)
{
    GString *out = g_string_new(NULL);
    bool bold = false;
    bool italic = false;
    const char *at = text;

    while (*at != '\0') {
        if (*at == '\\' && g_ascii_ispunct(at[1])) {
            add_escaped(out, at + 1, 1);
            at += 2;
        } else if (*at == '`') {
            const char *end = strchr(at + 1, '`');
            if (end == NULL) {
                report(help, "code that does not end: %s", at);
                break;
            }
            g_string_append(out, "<tt>");
            add_escaped(out, at + 1, (size_t)(end - at) - 1);
            g_string_append(out, "</tt>");
            at = end + 1;
        } else if (g_str_has_prefix(at, "**")) {
            g_string_append(out, bold ? "</b>" : "<b>");
            bold = !bold;
            at += 2;
        } else if (*at == '*'
                   && (italic || (at[1] != '\0' && !g_ascii_isspace(at[1])))) {
            g_string_append(out, italic ? "</i>" : "<i>");
            italic = !italic;
            at++;
        } else if (*at == '[') {
            const size_t length = add_link(help, out, at);
            if (length == 0) {
                g_string_append_c(out, '[');
            }
            at += MAX(length, 1);
        } else {
            if ((*at == '<' && (g_ascii_isalpha(at[1]) || at[1] == '/'))
                || g_str_has_prefix(at, "![")) {
                report(help, "HTML or an image, which is not supported: %s", at);
            }
            const size_t length = (size_t)(g_utf8_next_char(at) - at);
            add_escaped(out, at, length);
            at += length;
        }
    }
    if (!is_well_formed(out->str)) {
        report(help, "bold or italics that do not match: %s", text);
    }
    return g_string_free(out, FALSE);
}

/* ---- The blocks of a page ---- */

struct block {
    const char *kind; /* NULL if there is no block. */
    int depth;
    int number;
    GString *text;
};

static void end_block(struct help *help, struct block *block,
                      block_handler handler, void *data)
{
    if (block->kind != NULL) {
        handler(help, block->kind, block->depth, block->number, block->text->str,
                data);
    }
    block->kind = NULL;
    block->depth = 0;
    block->number = 0;
    g_string_truncate(block->text, 0);
}

/* Starts a list item if the line is one. */
static bool start_item(struct help *help, struct block *block, const char *line,
                       block_handler handler, void *data)
{
    const size_t indent = strspn(line, " ");
    const char *at = line + indent;
    const size_t digits = strspn(at, G_CSET_DIGITS);
    const bool numbered = digits > 0 && digits < 4
        && g_str_has_prefix(at + digits, ". ");

    if (!numbered && !g_str_has_prefix(at, "- ") && !g_str_has_prefix(at, "* ")) {
        return false;
    }
    end_block(help, block, handler, data);
    if (indent >= 4) {
        report(help, "list with more than two levels: %s", at);
    }
    block->kind = numbered ? "ol" : "li";
    block->depth = indent >= 2 ? 2 : 1;
    block->number = numbered ? atoi(at) : 0;
    g_string_assign(block->text, at + (numbered ? digits : 0) + 2);
    return true;
}

static void check_line(struct help *help, const char *line)
{
    if (line[0] == '|' || line[0] == '>' || line[0] == '#') {
        report(help, "table, quote or heading that is not supported: %s", line);
    }
}

static void for_each_block(struct help *help, const char *text,
                           block_handler handler, void *data)
{
    char **lines = g_strsplit(text, "\n", -1);
    struct block block = {.text = g_string_new(NULL)};
    bool in_code = false;

    for (char **next = lines; *next != NULL; next++) {
        char *line = g_strchomp(*next);
        const char *start = line + strspn(line, " ");

        if (g_str_has_prefix(start, "```")) {
            end_block(help, &block, handler, data);
            in_code = !in_code;
            block.kind = in_code ? "code" : NULL;
        } else if (in_code) {
            if (block.text->len > 0) {
                g_string_append_c(block.text, '\n');
            }
            g_string_append(block.text, line);
        } else if (*start == '\0') {
            end_block(help, &block, handler, data);
        } else if (*start == TERM_MARK) {
            end_block(help, &block, handler, data);
            handler(help, "term", 0, 0, start + 1, data);
        } else if (g_str_has_prefix(start, "## ")
                   || g_str_has_prefix(start, "### ")) {
            end_block(help, &block, handler, data);
            const bool minor = start[2] == '#';
            handler(help, minor ? "h3" : "h2", 0, 0, start + (minor ? 4 : 3),
                    data);
        } else if (!start_item(help, &block, line, handler, data)) {
            check_line(help, start);
            if (block.kind == NULL) {
                block.kind = "p";
            } else {
                g_string_append_c(block.text, ' ');
            }
            g_string_append(block.text, start);
        }
    }
    if (in_code) {
        report(help, "code that does not end");
    }
    end_block(help, &block, handler, data);
    g_string_free(block.text, TRUE);
    g_strfreev(lines);
}

/* Collects the terms, which the other pages refer to. */
static void collect_term(struct help *help, const char *kind, int depth,
                         int number, const char *text, void *data)
{
    struct term **current = data;

    (void)depth;
    (void)number;
    if (g_str_equal(kind, "term")) {
        if (!is_name(text) || g_hash_table_contains(help->terms, text)) {
            report(help, "term that is invalid or used twice: %s", text);
            *current = NULL;
            return;
        }
        *current = g_new0(struct term, 1);
        (*current)->title = g_strdup("");
        (*current)->text = g_strdup("");
        g_hash_table_insert(help->terms, g_strdup(text), *current);
    } else if (g_str_equal(kind, "h2")) {
        *current = NULL;
    } else if (*current != NULL) {
        char **field = g_str_equal(kind, "h3") ? &(*current)->title
                                               : &(*current)->text;
        char *escaped = g_markup_escape_text(text, -1);
        char *joined = g_strconcat(*field, **field != '\0' ? " " : "", escaped,
                                   NULL);
        if (strpbrk(text, "[*`") != NULL) {
            report(help, "links and styles are not supported in a term: %s",
                   text);
        }
        g_free(*field);
        g_free(escaped);
        *field = joined;
    }
}

static void write_block(struct help *help, const char *kind, int depth,
                        int number, const char *text, void *data)
{
    (void)data;
    if (g_str_equal(kind, "term")) {
        return;
    }
    char *markup = g_str_equal(kind, "code") ? g_markup_escape_text(text, -1)
                                             : to_markup(help, text);
    g_strdelimit(markup, "\t", ' ');
    /* One line for each block. */
    char **lines = g_strsplit(markup, "\n", -1);
    char *line = g_strjoinv("&#10;", lines);
    g_string_append_printf(help->output, "%s\t%d\t%d\t%s\n", kind, depth, number,
                           line);
    g_free(line);
    g_strfreev(lines);
    g_free(markup);
}

/* ---- The files ---- */

/* Keeps the keys of the terms, and removes all other comments. */
static char *remove_comments(const char *text)
{
    GRegex *term = g_regex_new("<!--\\s*term:\\s*(\\S+)\\s*-->",
                               G_REGEX_DEFAULT, G_REGEX_MATCH_DEFAULT, NULL);
    GRegex *comment = g_regex_new("<!--.*?-->", G_REGEX_DOTALL,
                                  G_REGEX_MATCH_DEFAULT, NULL);
    char *marked = g_regex_replace(term, text, -1, 0, "\\x{1}\\1",
                                   G_REGEX_MATCH_DEFAULT, NULL);
    char *result = g_regex_replace_literal(comment, marked, -1, 0, "",
                                           G_REGEX_MATCH_DEFAULT, NULL);

    g_free(marked);
    g_regex_unref(comment);
    g_regex_unref(term);
    return result;
}

static bool read_page(struct help *help, const char *directory, const char *file)
{
    char *path = g_build_filename(directory, file, NULL);
    char *name = g_strndup(file, strlen(file) - strlen(".md"));
    char *text = NULL;
    const bool ok = is_name(name) && g_file_get_contents(path, &text, NULL, NULL)
        && g_utf8_validate(text, -1, NULL) && strchr(text, TERM_MARK) == NULL;

    if (ok) {
        g_ptr_array_add(help->names, g_strdup(name));
        g_hash_table_insert(help->texts, g_strdup(name), remove_comments(text));
    } else {
        fprintf(stderr, "%s: cannot be used as a page\n", path);
    }
    g_free(text);
    g_free(name);
    g_free(path);
    return ok;
}

static bool read_pages(struct help *help, const char *directory)
{
    GDir *dir = g_dir_open(directory, 0, NULL);
    const char *file;
    bool ok = dir != NULL;

    while (ok && (file = g_dir_read_name(dir)) != NULL) {
        /* The sidebar and footer of the wiki start with an underscore. */
        if (g_str_has_suffix(file, ".md") && file[0] != '_' && file[0] != '.') {
            ok = read_page(help, directory, file);
        }
    }
    g_clear_pointer(&dir, g_dir_close);
    g_ptr_array_sort_values(help->names, (GCompareFunc)strcmp);
    return ok;
}

static void write_terms(struct help *help)
{
    GList *keys = g_list_sort(g_hash_table_get_keys(help->terms),
                              (GCompareFunc)strcmp);

    for (GList *key = keys; key != NULL; key = key->next) {
        const struct term *term = g_hash_table_lookup(help->terms, key->data);
        if (*term->title == '\0' || *term->text == '\0') {
            report(help, "term without a heading or text: %s",
                   (const char *)key->data);
        }
        g_string_append_printf(help->output, "term\t%s\t%s\t%s\n",
                               (const char *)key->data, term->title, term->text);
    }
    g_list_free(keys);
}

static bool write_page(struct help *help)
{
    char *file = g_strdup_printf("%s/%s.help", help->language, help->page);
    char *path = g_build_filename(help->directory, file, NULL);
    char *checksum = g_compute_checksum_for_string(
        G_CHECKSUM_SHA256, help->output->str, (gssize)help->output->len);
    const bool ok = g_file_set_contents(path, help->output->str,
                                        (gssize)help->output->len, NULL);

    g_string_append_printf(help->checksums, "    {\"%s\",\n     \"%s\"},\n",
                           file, checksum);
    if (!ok) {
        fprintf(stderr, "%s: cannot be written\n", path);
    }
    g_free(checksum);
    g_free(path);
    g_free(file);
    return ok;
}

static bool convert(struct help *help)
{
    const char *glossary = g_hash_table_lookup(help->texts, GLOSSARY);
    struct term *current = NULL;
    bool ok = true;

    /* First, since the other pages refer to the terms. */
    if (glossary != NULL) {
        help->page = GLOSSARY;
        for_each_block(help, glossary, collect_term, &current);
    }
    for (guint i = 0; ok && i < help->names->len; i++) {
        help->page = g_ptr_array_index(help->names, i);
        g_string_truncate(help->output, 0);
        if (g_str_equal(help->page, GLOSSARY)) {
            write_terms(help);
        }
        for_each_block(help, g_hash_table_lookup(help->texts, help->page),
                       write_block, NULL);
        ok = write_page(help);
    }
    return ok && help->errors == 0;
}

static bool has_required_pages(const struct help *help, char **names)
{
    bool ok = true;

    for (; *names != NULL; names++) {
        if (!g_hash_table_contains(help->texts, *names)) {
            fprintf(stderr, "The program refers to a page that does not exist: "
                            "%s\n", *names);
            ok = false;
        }
    }
    return ok;
}

int main(int argc, char **argv)
{
    if (argc < 5 || !is_name(argv[3])) {
        fputs("Usage: help-pages WIKI-DIRECTORY OUTPUT-DIRECTORY LANGUAGE "
              "CHECKSUMS.c [REQUIRED-PAGE]...\n", stderr);
        return 2;
    }
    struct help help = {
        .names = g_ptr_array_new_with_free_func(g_free),
        .texts = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free),
        .terms = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
                                       term_free),
        .output = g_string_new(NULL),
        .checksums = g_string_new("/* Made by help-pages. Do not edit. */\n"
                                  "#include \"app/help_file.h\"\n\n"
                                  "const struct guardian_help_checksum "
                                  "guardian_help_checksums[] = {\n"),
        .directory = argv[2],
        .language = argv[3]
    };
    char *directory = g_build_filename(argv[2], argv[3], NULL);
    const bool ok = g_mkdir_with_parents(directory, 0755) == 0
        && read_pages(&help, argv[1]) && has_required_pages(&help, argv + 5)
        && convert(&help);

    /* Last, so that the build starts over after an error. */
    g_string_append(help.checksums, "    {NULL, NULL}\n};\n");
    const bool written = ok
        && g_file_set_contents(argv[4], help.checksums->str, -1, NULL);
    g_free(directory);
    g_string_free(help.checksums, TRUE);
    g_string_free(help.output, TRUE);
    g_hash_table_unref(help.terms);
    g_hash_table_unref(help.texts);
    g_ptr_array_unref(help.names);
    return written ? EXIT_SUCCESS : EXIT_FAILURE;
}
