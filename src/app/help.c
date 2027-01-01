/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "app/help.h"

#include "app/help_file.h"

#include <libintl.h>
#include <stdlib.h>
#include <string.h>

#define _(text) gettext(text)

#define GLOSSARY "Glossary"
#define PAGE_LINK "page:"
#define TERM_LINK "term:"
#define FORWARD "guardian-forward" /* GQueue of names, the next one first. */
#define ACTIONS "guardian-actions"
#define NAME "guardian-help-page"
#define TEXT_WIDTH 640
#define POPOVER_CHARACTERS 42

/* ---- The contents ---- */

/* The lines of a page, split into fields. NULL if it cannot be shown. */
static GPtrArray *load_page(const char *name)
{
    char *text = guardian_help_load(name);

    if (text == NULL) {
        return NULL;
    }
    GPtrArray *lines = g_ptr_array_new_with_free_func((GDestroyNotify)g_strfreev);
    char **all = g_strsplit(text, "\n", -1);
    for (char **line = all; *line != NULL; line++) {
        char **fields = g_strsplit(*line, "\t", 4);
        if (g_strv_length(fields) == 4) {
            g_ptr_array_add(lines, fields);
        } else {
            g_strfreev(fields);
        }
    }
    g_strfreev(all);
    g_free(text);
    return lines;
}

/* ---- Links ---- */

static gboolean free_popover(gpointer popover)
{
    gtk_widget_unparent(popover);
    g_object_unref(popover);
    return G_SOURCE_REMOVE;
}

/* The popover is still in use while the signal is handled. */
static void on_popover_closed(GtkPopover *popover)
{
    g_idle_add(free_popover, g_object_ref(popover));
}

static GtkWidget *wrapped_label(const char *markup)
{
    GtkWidget *label = gtk_label_new(NULL);

    gtk_label_set_markup(GTK_LABEL(label), markup);
    gtk_label_set_wrap(GTK_LABEL(label), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(label), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_xalign(GTK_LABEL(label), 0.0F);
    return label;
}

/* Explains a term where the user clicked, without leaving the page. */
static void show_popover(GtkWidget *label, char **fields)
{
    GtkWidget *popover = gtk_popover_new();
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget *title = wrapped_label(fields[2]);
    GtkWidget *text = wrapped_label(fields[3]);
    GtkEventController *pointer =
        g_object_get_data(G_OBJECT(label), "guardian-pointer");

    gtk_widget_add_css_class(title, "heading");
    gtk_label_set_max_width_chars(GTK_LABEL(text), POPOVER_CHARACTERS);
    gtk_widget_set_margin_top(box, 6);
    gtk_widget_set_margin_bottom(box, 6);
    gtk_widget_set_margin_start(box, 6);
    gtk_widget_set_margin_end(box, 6);
    gtk_box_append(GTK_BOX(box), title);
    gtk_box_append(GTK_BOX(box), text);
    gtk_popover_set_child(GTK_POPOVER(popover), box);
    gtk_widget_set_parent(popover, label);
    /* With the keyboard, the popover points to the whole paragraph. */
    if (pointer != NULL
        && gtk_event_controller_motion_contains_pointer(
            GTK_EVENT_CONTROLLER_MOTION(pointer))) {
        const graphene_point_t *at =
            g_object_get_data(G_OBJECT(label), "guardian-position");
        if (at != NULL) {
            const GdkRectangle place = {(int)at->x, (int)at->y, 1, 1};
            gtk_popover_set_pointing_to(GTK_POPOVER(popover), &place);
        }
    }
    g_signal_connect(popover, "closed", G_CALLBACK(on_popover_closed), NULL);
    gtk_popover_popup(GTK_POPOVER(popover));
}

static void show_term(GtkWidget *label, const char *key)
{
    GPtrArray *lines = load_page(GLOSSARY);

    for (guint i = 0; lines != NULL && i < lines->len; i++) {
        char **fields = g_ptr_array_index(lines, i);
        if (g_str_equal(fields[0], "term") && g_str_equal(fields[1], key)) {
            show_popover(label, fields);
            break;
        }
    }
    g_clear_pointer(&lines, g_ptr_array_unref);
}

static void on_motion(GtkEventControllerMotion *pointer, double x, double y,
                      gpointer position)
{
    (void)pointer;
    graphene_point_init(position, (float)x, (float)y);
}

static gboolean on_link(GtkLabel *label, const char *uri, gpointer data)
{
    (void)data;
    if (g_str_has_prefix(uri, PAGE_LINK)) {
        guardian_help_open(GTK_WIDGET(label), uri + strlen(PAGE_LINK));
        return TRUE;
    }
    if (g_str_has_prefix(uri, TERM_LINK)) {
        show_term(GTK_WIDGET(label), uri + strlen(TERM_LINK));
        return TRUE;
    }
    return FALSE; /* GTK opens it in the browser. */
}

static void handle_links(GtkWidget *label)
{
    GtkEventController *pointer = gtk_event_controller_motion_new();
    graphene_point_t *position = graphene_point_alloc();

    graphene_point_init(position, 0, 0);
    g_object_set_data_full(G_OBJECT(label), "guardian-position", position,
                           (GDestroyNotify)graphene_point_free);
    g_object_set_data(G_OBJECT(label), "guardian-pointer", pointer);
    g_signal_connect(pointer, "motion", G_CALLBACK(on_motion), position);
    gtk_widget_add_controller(label, pointer);
    g_signal_connect(label, "activate-link", G_CALLBACK(on_link), NULL);
}

/* ---- A page ---- */

static GtkWidget *build_item(const char *mark, int depth, const char *markup)
{
    GtkWidget *item = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *bullet = gtk_label_new(mark);
    GtkWidget *text = wrapped_label(markup);

    gtk_widget_set_margin_start(item, depth > 1 ? 30 : 12);
    gtk_widget_set_valign(bullet, GTK_ALIGN_START);
    gtk_widget_set_hexpand(text, TRUE);
    handle_links(text);
    gtk_box_append(GTK_BOX(item), bullet);
    gtk_box_append(GTK_BOX(item), text);
    return item;
}

static GtkWidget *build_code(const char *markup)
{
    GtkWidget *text = wrapped_label(markup);
    GtkWidget *frame = adw_bin_new();

    gtk_label_set_selectable(GTK_LABEL(text), TRUE);
    gtk_widget_add_css_class(text, "monospace");
    gtk_widget_set_margin_top(text, 9);
    gtk_widget_set_margin_bottom(text, 9);
    gtk_widget_set_margin_start(text, 12);
    gtk_widget_set_margin_end(text, 12);
    /* Commands are read from left to right in every language. */
    gtk_widget_set_direction(text, GTK_TEXT_DIR_LTR);
    gtk_widget_add_css_class(frame, "card");
    adw_bin_set_child(ADW_BIN(frame), text);
    return frame;
}

static GtkWidget *build_block(char **fields)
{
    const char *kind = fields[0];
    const int depth = atoi(fields[1]);
    const char *markup = fields[3];

    if (g_str_equal(kind, "code")) {
        return build_code(markup);
    }
    if (g_str_equal(kind, "li")) {
        return build_item("•", depth, markup);
    }
    if (g_str_equal(kind, "ol")) {
        char *mark = g_strconcat(fields[2], ".", NULL);
        GtkWidget *item = build_item(mark, depth, markup);
        g_free(mark);
        return item;
    }
    GtkWidget *text = wrapped_label(markup);
    handle_links(text);
    if (kind[0] == 'h') {
        gtk_widget_add_css_class(text, kind[1] == '2' ? "title-3" : "heading");
        gtk_widget_set_margin_top(text, 12);
    }
    return text;
}

/* Where the newest version of the page is. */
static GtkWidget *build_footer(const char *page)
{
    GString *markup = g_string_new(NULL);

    if (!g_str_equal(page, GLOSSARY)) {
        g_string_append_printf(markup, "<a href=\"" PAGE_LINK GLOSSARY "\">%s</a>"
                               " · ", _("Glossary"));
    }
    g_string_append_printf(markup, "<a href=\"" GUARDIAN_WEBSITE "/wiki/%s\">%s"
                           "</a>", page, _("This page on the web"));
    GtkWidget *footer = wrapped_label(markup->str);
    gtk_widget_add_css_class(footer, "caption");
    gtk_widget_set_margin_top(footer, 24);
    handle_links(footer);
    g_string_free(markup, TRUE);
    return footer;
}

/* NULL if the page cannot be shown. */
static AdwNavigationPage *build_page(const char *name)
{
    GPtrArray *lines = load_page(name);

    if (lines == NULL) {
        return NULL;
    }
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    GtkWidget *clamp = adw_clamp_new();
    GtkWidget *scrolled = gtk_scrolled_window_new();
    GtkWidget *view = adw_toolbar_view_new();
    char *title = g_strconcat("Guardian: ", name, NULL);

    for (guint i = 0; i < lines->len; i++) {
        char **fields = g_ptr_array_index(lines, i);
        if (!g_str_equal(fields[0], "term")) {
            gtk_box_append(GTK_BOX(box), build_block(fields));
        }
    }
    g_ptr_array_unref(lines);
    gtk_box_append(GTK_BOX(box), build_footer(name));
    gtk_widget_set_margin_top(box, 12);
    gtk_widget_set_margin_bottom(box, 24);
    gtk_widget_set_margin_start(box, 18);
    gtk_widget_set_margin_end(box, 18);
    adw_clamp_set_maximum_size(ADW_CLAMP(clamp), TEXT_WIDTH);
    adw_clamp_set_child(ADW_CLAMP(clamp), box);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled), clamp);
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(view),
                                 guardian_help_header_new());
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(view), scrolled);

    g_strdelimit(title, "-", ' ');
    AdwNavigationPage *page = adw_navigation_page_new(view, title);
    g_object_set_data_full(G_OBJECT(page), NAME, g_strdup(name), g_free);
    g_free(title);
    return page;
}

/* ---- Back and forward ---- */

static void update_buttons(AdwNavigationView *view)
{
    GQueue *forward = g_object_get_data(G_OBJECT(view), FORWARD);
    GActionMap *actions = g_object_get_data(G_OBJECT(view), ACTIONS);
    AdwNavigationPage *page = adw_navigation_view_get_visible_page(view);
    const bool can_go_back = page != NULL
        && adw_navigation_view_get_previous_page(view, page) != NULL;

    g_simple_action_set_enabled(
        G_SIMPLE_ACTION(g_action_map_lookup_action(actions, "back")),
        can_go_back);
    g_simple_action_set_enabled(
        G_SIMPLE_ACTION(g_action_map_lookup_action(actions, "forward")),
        !g_queue_is_empty(forward));
}

static void on_popped(AdwNavigationView *view, AdwNavigationPage *page)
{
    GQueue *forward = g_object_get_data(G_OBJECT(view), FORWARD);
    const char *name = g_object_get_data(G_OBJECT(page), NAME);

    if (name != NULL) {
        g_queue_push_head(forward, g_strdup(name));
    }
    update_buttons(view);
}

/* Going anywhere else than forward starts a new path, as in a web browser. */
static void on_pushed(AdwNavigationView *view)
{
    GQueue *forward = g_object_get_data(G_OBJECT(view), FORWARD);
    AdwNavigationPage *page = adw_navigation_view_get_visible_page(view);
    const char *name = g_object_get_data(G_OBJECT(page), NAME);

    if (g_strcmp0(g_queue_peek_head(forward), name) == 0) {
        g_free(g_queue_pop_head(forward));
    } else {
        g_queue_clear_full(forward, g_free);
    }
    update_buttons(view);
}

/* For the keyboard shortcut and the gesture. */
static AdwNavigationPage *on_get_next(AdwNavigationView *view)
{
    GQueue *forward = g_object_get_data(G_OBJECT(view), FORWARD);
    const char *name = g_queue_peek_head(forward);
    AdwNavigationPage *page = name != NULL ? build_page(name) : NULL;

    return page != NULL ? g_object_ref_sink(page) : NULL;
}

static void on_forward(AdwNavigationView *view)
{
    GQueue *forward = g_object_get_data(G_OBJECT(view), FORWARD);
    AdwNavigationPage *page = g_queue_is_empty(forward)
        ? NULL : build_page(g_queue_peek_head(forward));

    if (page != NULL) {
        adw_navigation_view_push(view, page);
    }
}

static void on_back(AdwNavigationView *view)
{
    adw_navigation_view_pop(view);
}

static void add_action(GSimpleActionGroup *actions, const char *name,
                       GCallback handler, GtkWidget *view)
{
    GSimpleAction *action = g_simple_action_new(name, NULL);

    g_simple_action_set_enabled(action, FALSE);
    g_signal_connect_swapped(action, "activate", handler, view);
    g_action_map_add_action(G_ACTION_MAP(actions), G_ACTION(action));
    g_object_unref(action);
}

static void free_queue(gpointer queue)
{
    g_queue_free_full(queue, g_free);
}

AdwNavigationView *guardian_help_view_new(void)
{
    GtkWidget *view = adw_navigation_view_new();
    GSimpleActionGroup *actions = g_simple_action_group_new();

    g_object_set_data_full(G_OBJECT(view), FORWARD, g_queue_new(), free_queue);
    add_action(actions, "back", G_CALLBACK(on_back), view);
    add_action(actions, "forward", G_CALLBACK(on_forward), view);
    gtk_widget_insert_action_group(view, "help", G_ACTION_GROUP(actions));
    g_object_set_data_full(G_OBJECT(view), ACTIONS, actions, g_object_unref);
    g_signal_connect(view, "popped", G_CALLBACK(on_popped), NULL);
    g_signal_connect(view, "pushed", G_CALLBACK(on_pushed), NULL);
    g_signal_connect(view, "get-next-page", G_CALLBACK(on_get_next), NULL);
    return ADW_NAVIGATION_VIEW(view);
}

static void add_button(GtkWidget *box, const char *icon, const char *text,
                       const char *action)
{
    GtkWidget *button = gtk_button_new_from_icon_name(icon);

    gtk_widget_set_tooltip_text(button, text);
    gtk_actionable_set_action_name(GTK_ACTIONABLE(button), action);
    gtk_box_append(GTK_BOX(box), button);
}

GtkWidget *guardian_help_header_new(void)
{
    GtkWidget *header = adw_header_bar_new();
    GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);

    /* Like the settings of an extension: a dialog that can only be closed. */
    adw_header_bar_set_decoration_layout(ADW_HEADER_BAR(header), ":close");
    /* Both buttons are always there, and insensitive when they have no use, so
     * that they never move. The button of libadwaita is hidden instead. */
    adw_header_bar_set_show_back_button(ADW_HEADER_BAR(header), FALSE);
    gtk_widget_add_css_class(buttons, "linked");
    add_button(buttons, "go-previous-symbolic", _("Back"), "help.back");
    add_button(buttons, "go-next-symbolic", _("Forward"), "help.forward");
    adw_header_bar_pack_start(ADW_HEADER_BAR(header), buttons);
    return header;
}

void guardian_help_open(GtkWidget *widget, const char *name)
{
    GtkWidget *view = gtk_widget_get_ancestor(widget, ADW_TYPE_NAVIGATION_VIEW);
    AdwNavigationPage *page = view != NULL ? build_page(name) : NULL;

    if (page != NULL) {
        adw_navigation_view_push(ADW_NAVIGATION_VIEW(view), page);
        return;
    }
    char *address = g_strconcat(GUARDIAN_WEBSITE "/wiki/", name, NULL);
    GtkUriLauncher *launcher = gtk_uri_launcher_new(address);
    GtkRoot *root = gtk_widget_get_root(widget);
    gtk_uri_launcher_launch(launcher, GTK_IS_WINDOW(root) ? GTK_WINDOW(root) : NULL,
                            NULL, NULL, NULL);
    g_object_unref(launcher);
    g_free(address);
}

/* The group does not give access to the label with its description. */
static GtkWidget *find_label(GtkWidget *widget, const char *markup)
{
    if (GTK_IS_LABEL(widget)
        && g_strcmp0(gtk_label_get_label(GTK_LABEL(widget)), markup) == 0) {
        return widget;
    }
    for (GtkWidget *child = gtk_widget_get_first_child(widget); child != NULL;
         child = gtk_widget_get_next_sibling(child)) {
        GtkWidget *label = find_label(child, markup);
        if (label != NULL) {
            return label;
        }
    }
    return NULL;
}

static char *add_link(const char *text, const char *page)
{
    const bool has_text = text != NULL && *text != '\0';
    const bool ends = has_text && g_str_has_suffix(text, ".");
    char *escaped = g_markup_escape_text(has_text ? text : "", -1);
    char *markup = g_strdup_printf("%s%s<a href=\"" PAGE_LINK "%s\">%s</a>",
                                   escaped, ends ? " " : has_text ? ". " : "",
                                   page, _("Read more"));

    g_free(escaped);
    return markup;
}

GtkWidget *guardian_help_label_new(void)
{
    GtkWidget *label = gtk_label_new(NULL);

    handle_links(label);
    return label;
}

void guardian_help_label_set(GtkWidget *label, const char *text,
                             const char *page)
{
    char *markup = add_link(text, page);

    /* Setting it again would take the focus from the link. */
    if (g_strcmp0(gtk_label_get_label(GTK_LABEL(label)), markup) != 0) {
        gtk_label_set_markup(GTK_LABEL(label), markup);
    }
    g_free(markup);
}

void guardian_help_add_link(AdwPreferencesGroup *group, const char *page)
{
    char *markup =
        add_link(adw_preferences_group_get_description(group), page);

    adw_preferences_group_set_description(group, markup);
    GtkWidget *label = find_label(GTK_WIDGET(group), markup);
    if (label != NULL) {
        handle_links(label);
    }
    g_free(markup);
}
