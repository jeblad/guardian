/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

/* The settings application. It needs no privileges and touches no files: the
 * service decides whether a change is allowed, and carries it out. */

#include "bus/names.h"

#include <adwaita.h>
#include <libintl.h>
#include <locale.h>
#include <stdbool.h>
#include <stdlib.h>

#define _(text) gettext(text)
#define N_(text) (text)

/* Long enough for the user to enter a password. */
#define TIMEOUT_MS 120000
/* For the controls only. The service has the final say. */
#define SECONDS_MIN 1
#define SECONDS_MAX 60

struct app {
    GDBusProxy *service;
    bool busy;     /* Waiting for the service to carry out a change. */
    bool updating; /* The controls are being set by the program. */

    /* The settings of the service, as last seen. */
    bool saved_keys_on;
    guint32 saved_seconds;
    bool loaded;
    GVariant *keys;
    GVariant *drives;

    /* What the editor is open for: a registered key, or a new one. */
    char *edited_id;
    char *new_drive;

    GtkWindow *window;
    AdwToastOverlay *toasts;
    AdwActionRow *status;
    AdwSpinRow *seconds;
    GtkWidget *lock_group;
    GtkWidget *keys_group;
    GtkWidget *keys_on;
    GtkListBox *key_list;
    GtkWidget *add_row;
    GtkWidget *drive_menu;
    GtkListBox *drive_list;
    AdwEntryRow *editor;
    GtkWidget *trash;
    GtkWidget *save;
};

static bool is_running(const struct app *app)
{
    char *owner = app->service != NULL
        ? g_dbus_proxy_get_name_owner(app->service) : NULL;
    const bool running = owner != NULL;

    g_free(owner);
    return running;
}

/* Returns the property if the service has it and the type is right. */
static GVariant *service_value(const struct app *app, const char *name,
                               const char *type)
{
    GVariant *value = is_running(app)
        ? g_dbus_proxy_get_cached_property(app->service, name) : NULL;

    if (value != NULL
        && !g_variant_is_of_type(value, G_VARIANT_TYPE(type))) {
        g_clear_pointer(&value, g_variant_unref);
    }
    return value;
}

static bool service_boolean(const struct app *app, const char *name)
{
    GVariant *value = service_value(app, name, "b");
    const bool result = value != NULL && g_variant_get_boolean(value);

    g_clear_pointer(&value, g_variant_unref);
    return result;
}

static guint32 chosen_seconds(const struct app *app)
{
    return (guint32)adw_spin_row_get_value(app->seconds);
}

static bool chosen_keys_on(const struct app *app)
{
    return gtk_switch_get_active(GTK_SWITCH(app->keys_on));
}

static bool is_changed(const struct app *app)
{
    return chosen_keys_on(app) != app->saved_keys_on
        || chosen_seconds(app) != app->saved_seconds;
}

static bool is_editing(const struct app *app)
{
    return app->edited_id != NULL || app->new_drive != NULL;
}

static void update_controls(struct app *app)
{
    const bool usable = is_running(app) && !app->busy;
    const bool drives = app->drives != NULL
        && g_variant_n_children(app->drives) > 0;

    gtk_widget_set_sensitive(app->lock_group, usable);
    gtk_widget_set_sensitive(app->keys_group, usable);
    gtk_widget_set_sensitive(app->save, usable && is_changed(app));
    /* The editor takes the place of the plus sign. */
    gtk_widget_set_visible(GTK_WIDGET(app->editor), is_editing(app));
    gtk_widget_set_visible(app->trash, app->edited_id != NULL);
    gtk_widget_set_visible(app->add_row, !is_editing(app));
    gtk_widget_set_sensitive(app->add_row, drives);
}

static void on_edited(struct app *app)
{
    if (!app->updating) {
        update_controls(app);
    }
}

static void show_status(struct app *app)
{
    const char *title;
    const char *subtitle = "";

    if (!is_running(app)) {
        title = _("The Guardian service is not running.");
    } else if (!service_boolean(app, "MemoryKeys")) {
        title = _("Memory keys are turned off.");
    } else if (service_boolean(app, "KeyPresent")) {
        title = _("A memory key is connected.");
    } else if (service_boolean(app, "Armed")) {
        title = _("The key is gone. The screen is about to be locked.");
    } else {
        title = _("Waiting for a memory key.");
        subtitle = _("The screen is not locked until a key has been connected.");
    }
    if (service_boolean(app, "DryRun")) {
        subtitle = _("This is a dry run. The screen is never locked.");
    }
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(app->status), title);
    adw_action_row_set_subtitle(app->status, subtitle);
}

static void close_editor(struct app *app)
{
    g_clear_pointer(&app->edited_id, g_free);
    g_clear_pointer(&app->new_drive, g_free);
    update_controls(app);
}

static void open_editor(struct app *app, const char *id, const char *drive,
                        const char *name)
{
    g_set_str(&app->edited_id, id);
    g_set_str(&app->new_drive, drive);
    adw_preferences_row_set_title(
        ADW_PREFERENCES_ROW(app->editor),
        id != NULL ? _("Name of the memory key") : _("Name of the new key"));
    gtk_editable_set_text(GTK_EDITABLE(app->editor), name);
    update_controls(app);
    gtk_widget_grab_focus(GTK_WIDGET(app->editor));
    gtk_editable_select_region(GTK_EDITABLE(app->editor), 0, -1);
}

static void on_key_activated(AdwActionRow *row, gpointer data)
{
    open_editor(data, g_object_get_data(G_OBJECT(row), "id"), NULL,
                adw_preferences_row_get_title(ADW_PREFERENCES_ROW(row)));
}

/* A row whose texts come from outside, and must not be read as markup. */
static GtkWidget *plain_row(const char *title, const char *subtitle)
{
    GtkWidget *row = adw_action_row_new();

    adw_preferences_row_set_use_markup(ADW_PREFERENCES_ROW(row), FALSE);
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), title);
    adw_action_row_set_subtitle(ADW_ACTION_ROW(row), subtitle);
    gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), TRUE);
    return row;
}

static char *describe_use(gint64 last_used, bool connected)
{
    if (connected) {
        return g_strdup(_("Connected"));
    }
    GDateTime *time = g_date_time_new_from_unix_local(last_used);
    char *when = time != NULL ? g_date_time_format(time, "%x %H:%M") : NULL;
    char *text = g_strdup_printf(_("Last used %s"), when != NULL ? when : "?");
    g_free(when);
    g_clear_pointer(&time, g_date_time_unref);
    return text;
}

static void show_keys(struct app *app)
{
    GVariantIter iterator;
    const char *id = NULL, *name = NULL, *serial = NULL;
    gint64 last_used = 0;
    gboolean connected = FALSE;
    bool edited_exists = false;
    int position = 0;
    GtkListBoxRow *old;

    /* The last two rows are the plus sign and the editor. */
    while ((old = gtk_list_box_get_row_at_index(app->key_list, 0)) != NULL
           && GTK_WIDGET(old) != app->add_row) {
        gtk_list_box_remove(app->key_list, GTK_WIDGET(old));
    }
    if (app->keys == NULL) {
        return;
    }
    g_variant_iter_init(&iterator, app->keys);
    while (g_variant_iter_next(&iterator, "(&s&s&sxb)", &id, &name, &serial,
                               &last_used, &connected)) {
        char *use = describe_use(last_used, connected);
        char *subtitle = serial[0] != '\0'
            ? g_strdup_printf("%s · %s", serial, use) : g_strdup(use);
        GtkWidget *row = plain_row(name, subtitle);
        g_object_set_data_full(G_OBJECT(row), "id", g_strdup(id), g_free);
        g_signal_connect(row, "activated", G_CALLBACK(on_key_activated), app);
        gtk_list_box_insert(app->key_list, row, position++);
        edited_exists = edited_exists || g_strcmp0(id, app->edited_id) == 0;
        g_free(subtitle);
        g_free(use);
    }
    if (app->edited_id != NULL && !edited_exists) {
        close_editor(app);
    }
}

/* Whether the drive that a new key is being made for is still there. */
static bool new_drive_exists(const struct app *app)
{
    GVariantIter iterator;
    const char *path = NULL;

    if (app->drives == NULL) {
        return false;
    }
    g_variant_iter_init(&iterator, app->drives);
    while (g_variant_iter_next(&iterator, "(&s&s&s)", &path, NULL, NULL)) {
        if (g_strcmp0(path, app->new_drive) == 0) {
            return true;
        }
    }
    return false;
}

/* Replaces *kept, and returns true if the value is a different one. */
static bool keep_value(GVariant **kept, GVariant *value)
{
    const bool same = *kept != NULL && value != NULL
        && g_variant_equal(*kept, value);

    g_clear_pointer(kept, g_variant_unref);
    *kept = value;
    return !same;
}

/* Shows the state of the service. Changes that the user has not saved yet are
 * left alone. */
static void refresh(struct app *app)
{
    GVariant *seconds = service_value(app, "HardLockSeconds", "u");

    if (seconds != NULL) {
        const bool edited = app->loaded && is_changed(app);
        app->saved_keys_on = service_boolean(app, "MemoryKeys");
        app->saved_seconds = g_variant_get_uint32(seconds);
        app->loaded = true;
        if (!edited) {
            app->updating = true;
            gtk_switch_set_active(GTK_SWITCH(app->keys_on), app->saved_keys_on);
            adw_spin_row_set_value(app->seconds, app->saved_seconds);
            app->updating = false;
        }
        g_variant_unref(seconds);
    }
    if (keep_value(&app->keys, service_value(app, "Keys", "a(sssxb)"))) {
        show_keys(app);
    }
    if (keep_value(&app->drives, service_value(app, "Drives", "a(sss)"))) {
        gtk_popover_popdown(GTK_POPOVER(app->drive_menu));
    }
    if (app->new_drive != NULL && !app->busy && !new_drive_exists(app)) {
        close_editor(app);
    }
    show_status(app);
    update_controls(app);
}

static void show_error(struct app *app, GError *error)
{
    char *name = g_dbus_error_get_remote_error(error);
    const char *text = _("The change could not be saved.");

    if (g_strcmp0(name, GUARDIAN_ERROR_INVALID) == 0) {
        text = _("The value is not valid.");
    } else if (g_strcmp0(name, GUARDIAN_ERROR_NOT_AUTHORIZED) == 0) {
        text = _("The change was not authorized.");
    }
    adw_toast_overlay_add_toast(app->toasts, adw_toast_new(text));
    g_free(name);
}

static void on_called(GObject *source, GAsyncResult *result, gpointer data)
{
    struct app *app = data;
    GError *error = NULL;
    GVariant *reply =
        g_dbus_proxy_call_finish(G_DBUS_PROXY(source), result, &error);

    app->busy = false;
    if (reply != NULL) {
        g_variant_unref(reply);
        adw_toast_overlay_add_toast(app->toasts, adw_toast_new(_("Saved")));
    } else {
        show_error(app, error);
        g_error_free(error);
    }
    refresh(app);
}

/* One change at a time: the controls are inactive until it is done. */
static void call_service(struct app *app, const char *method,
                         GVariant *arguments)
{
    app->busy = true;
    update_controls(app);
    g_dbus_proxy_call(app->service, method, arguments,
                      G_DBUS_CALL_FLAGS_NO_AUTO_START, TIMEOUT_MS, NULL,
                      on_called, app);
}

/* Sends all changed settings in one call, so that the user is asked for the
 * password only once. */
static void on_save(struct app *app)
{
    GVariantBuilder changes;

    g_variant_builder_init(&changes, G_VARIANT_TYPE("a{sv}"));
    if (chosen_keys_on(app) != app->saved_keys_on) {
        g_variant_builder_add(&changes, "{sv}", "MemoryKeys",
                              g_variant_new_boolean(chosen_keys_on(app)));
    }
    if (chosen_seconds(app) != app->saved_seconds) {
        g_variant_builder_add(&changes, "{sv}", "HardLockSeconds",
                              g_variant_new_uint32(chosen_seconds(app)));
    }
    call_service(app, "Change", g_variant_new("(a{sv})", &changes));
}

/* The user pressed Return in the editor. */
static void on_editor_done(struct app *app)
{
    const char *name = gtk_editable_get_text(GTK_EDITABLE(app->editor));
    const bool rename = app->edited_id != NULL;
    GVariant *arguments = g_variant_new(
        "(ss)", rename ? app->edited_id : app->new_drive, name);

    close_editor(app);
    call_service(app, rename ? "RenameKey" : "AddKey", arguments);
}

static void on_trash(struct app *app)
{
    GVariant *arguments = g_variant_new("(s)", app->edited_id);

    close_editor(app);
    call_service(app, "RemoveKey", arguments);
}

static gboolean on_editor_key(GtkEventControllerKey *controller, guint key,
                              guint code, GdkModifierType modifiers,
                              gpointer data)
{
    (void)controller;
    (void)code;
    (void)modifiers;
    if (key != GDK_KEY_Escape) {
        return GDK_EVENT_PROPAGATE;
    }
    close_editor(data);
    return GDK_EVENT_STOP;
}

static void on_drive_activated(AdwActionRow *row, gpointer data)
{
    struct app *app = data;

    gtk_popover_popdown(GTK_POPOVER(app->drive_menu));
    open_editor(app, NULL, g_object_get_data(G_OBJECT(row), "path"),
                adw_preferences_row_get_title(ADW_PREFERENCES_ROW(row)));
}

/* With one suitable memory stick, the editor opens at once. With several, the
 * user has to choose first. */
static void on_add(struct app *app)
{
    const char *path = NULL, *label = NULL, *serial = NULL;
    const gsize count =
        app->drives != NULL ? g_variant_n_children(app->drives) : 0;

    if (count == 1) {
        g_variant_get_child(app->drives, 0, "(&s&s&s)", &path, &label, &serial);
        open_editor(app, NULL, path, label);
        return;
    }
    gtk_list_box_remove_all(app->drive_list);
    for (gsize i = 0; i < count; i++) {
        g_variant_get_child(app->drives, i, "(&s&s&s)", &path, &label, &serial);
        GtkWidget *row = plain_row(label, serial);
        g_object_set_data_full(G_OBJECT(row), "path", g_strdup(path), g_free);
        g_signal_connect(row, "activated", G_CALLBACK(on_drive_activated), app);
        gtk_list_box_append(app->drive_list, row);
    }
    if (count > 0) {
        gtk_popover_popup(GTK_POPOVER(app->drive_menu));
    }
}

static void on_connected(GObject *source, GAsyncResult *result, gpointer data)
{
    struct app *app = data;

    (void)source;
    app->service = g_dbus_proxy_new_for_bus_finish(result, NULL);
    if (app->service != NULL) {
        g_signal_connect_swapped(app->service, "g-properties-changed",
                                 G_CALLBACK(refresh), app);
        g_signal_connect_swapped(app->service, "notify::g-name-owner",
                                 G_CALLBACK(refresh), app);
    }
    refresh(app);
}

static GtkWidget *build_status(struct app *app)
{
    GtkWidget *group = adw_preferences_group_new();

    app->status = ADW_ACTION_ROW(adw_action_row_new());
    adw_action_row_add_prefix(
        app->status, gtk_image_new_from_icon_name("dialog-password-symbolic"));
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group),
                              GTK_WIDGET(app->status));
    return group;
}

static GtkWidget *build_lock_group(struct app *app)
{
    GtkWidget *group = adw_preferences_group_new();

    app->lock_group = group;
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group),
                                    _("Screen lock"));
    app->seconds = ADW_SPIN_ROW(
        adw_spin_row_new_with_range(SECONDS_MIN, SECONDS_MAX, 1));
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(app->seconds),
                                  _("Seconds before hard locking"));
    adw_action_row_set_subtitle(
        ADW_ACTION_ROW(app->seconds),
        _("Time to come back when Guardian believes that you have left"));
    g_signal_connect_swapped(app->seconds, "notify::value",
                             G_CALLBACK(on_edited), app);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group),
                              GTK_WIDGET(app->seconds));
    return group;
}

static void build_editor(struct app *app)
{
    GtkEventController *keys = gtk_event_controller_key_new();

    app->editor = ADW_ENTRY_ROW(adw_entry_row_new());
    app->trash = gtk_button_new_from_icon_name("user-trash-symbolic");
    gtk_widget_set_tooltip_text(app->trash, _("Remove the memory key"));
    gtk_widget_set_valign(app->trash, GTK_ALIGN_CENTER);
    gtk_widget_add_css_class(app->trash, "flat");
    g_signal_connect_swapped(app->trash, "clicked", G_CALLBACK(on_trash), app);
    adw_entry_row_add_suffix(app->editor, app->trash);
    g_signal_connect_swapped(app->editor, "entry-activated",
                             G_CALLBACK(on_editor_done), app);
    /* Before the text field, so that Escape is not used up there. */
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(on_editor_key), app);
    gtk_widget_add_controller(GTK_WIDGET(app->editor), keys);
}

static void build_drive_menu(struct app *app)
{
    app->drive_menu = gtk_popover_new();
    app->drive_list = GTK_LIST_BOX(gtk_list_box_new());
    gtk_list_box_set_selection_mode(app->drive_list, GTK_SELECTION_NONE);
    gtk_widget_add_css_class(GTK_WIDGET(app->drive_list), "boxed-list");
    gtk_widget_set_size_request(GTK_WIDGET(app->drive_list), 320, -1);
    gtk_popover_set_child(GTK_POPOVER(app->drive_menu),
                          GTK_WIDGET(app->drive_list));
}

static GtkWidget *build_keys_group(struct app *app)
{
    GtkWidget *group = adw_preferences_group_new();

    app->keys_group = group;
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group),
                                    _("Memory keys"));
    adw_preferences_group_set_description(
        ADW_PREFERENCES_GROUP(group),
        _("The screen is locked when no memory key is connected"));
    app->keys_on = gtk_switch_new();
    gtk_widget_set_valign(app->keys_on, GTK_ALIGN_CENTER);
    gtk_widget_set_tooltip_text(app->keys_on, _("Use memory keys"));
    g_signal_connect_swapped(app->keys_on, "notify::active",
                             G_CALLBACK(on_edited), app);
    adw_preferences_group_set_header_suffix(ADW_PREFERENCES_GROUP(group),
                                            app->keys_on);

    app->key_list = GTK_LIST_BOX(gtk_list_box_new());
    gtk_list_box_set_selection_mode(app->key_list, GTK_SELECTION_NONE);
    gtk_widget_add_css_class(GTK_WIDGET(app->key_list), "boxed-list");

    app->add_row = adw_button_row_new();
    adw_button_row_set_start_icon_name(ADW_BUTTON_ROW(app->add_row),
                                       "list-add-symbolic");
    gtk_widget_set_tooltip_text(app->add_row, _("Add a memory key"));
    gtk_accessible_update_property(GTK_ACCESSIBLE(app->add_row),
                                   GTK_ACCESSIBLE_PROPERTY_LABEL,
                                   _("Add a memory key"), -1);
    g_signal_connect_swapped(app->add_row, "activated", G_CALLBACK(on_add), app);
    build_editor(app);
    gtk_list_box_append(app->key_list, app->add_row);
    gtk_list_box_append(app->key_list, GTK_WIDGET(app->editor));

    /* The menu hangs below the list, whose last row is the plus sign. */
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    build_drive_menu(app);
    gtk_box_append(GTK_BOX(box), GTK_WIDGET(app->key_list));
    gtk_box_append(GTK_BOX(box), app->drive_menu);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), box);
    return group;
}

static void build_window(struct app *app, GtkApplication *application)
{
    GtkWidget *window = adw_application_window_new(application);
    GtkWidget *header = adw_header_bar_new();
    GtkWidget *view = adw_toolbar_view_new();
    GtkWidget *page = adw_preferences_page_new();
    GtkWidget *toasts = adw_toast_overlay_new();
    AdwPreferencesPage *groups = ADW_PREFERENCES_PAGE(page);

    app->window = GTK_WINDOW(window);
    app->toasts = ADW_TOAST_OVERLAY(toasts);
    app->save = gtk_button_new_with_mnemonic(_("_Save"));
    gtk_widget_add_css_class(app->save, "suggested-action");
    g_signal_connect_swapped(app->save, "clicked", G_CALLBACK(on_save), app);
    adw_header_bar_pack_end(ADW_HEADER_BAR(header), app->save);

    adw_preferences_page_add(groups, ADW_PREFERENCES_GROUP(build_status(app)));
    adw_preferences_page_add(groups,
                             ADW_PREFERENCES_GROUP(build_lock_group(app)));
    adw_preferences_page_add(groups,
                             ADW_PREFERENCES_GROUP(build_keys_group(app)));
    adw_toast_overlay_set_child(app->toasts, page);
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(view), header);
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(view), toasts);

    gtk_window_set_title(app->window, "Guardian");
    gtk_window_set_default_size(app->window, 560, 640);
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(window), view);
}

static gboolean session_bus = FALSE;

static void on_activate(GtkApplication *application, gpointer data)
{
    struct app *app = data;

    if (app->window == NULL) {
        build_window(app, application);
        refresh(app);
        g_dbus_proxy_new_for_bus(
            session_bus ? G_BUS_TYPE_SESSION : G_BUS_TYPE_SYSTEM,
            G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START, NULL, GUARDIAN_BUS_NAME,
            GUARDIAN_BUS_PATH, GUARDIAN_BUS_INTERFACE, NULL, on_connected, app);
    }
    gtk_window_present(app->window);
}

int main(int argc, char **argv)
{
    static const GOptionEntry options[] = {
        {"session-bus", 0, 0, G_OPTION_ARG_NONE, &session_bus,
         N_("Use a service started with --session-bus"), NULL},
        {NULL, 0, 0, G_OPTION_ARG_NONE, NULL, NULL, NULL}
    };
    /* Static: a call to the service may still be pending when main returns. */
    static struct app app;

    setlocale(LC_ALL, "");
    bindtextdomain(GUARDIAN_TEXT_DOMAIN, GUARDIAN_LOCALE_DIR);
    bind_textdomain_codeset(GUARDIAN_TEXT_DOMAIN, "UTF-8");
    textdomain(GUARDIAN_TEXT_DOMAIN);

    AdwApplication *application =
        adw_application_new(GUARDIAN_SETTINGS_ID, G_APPLICATION_DEFAULT_FLAGS);
    g_application_add_main_option_entries(G_APPLICATION(application), options);
    g_signal_connect(application, "activate", G_CALLBACK(on_activate), &app);
    const int status =
        g_application_run(G_APPLICATION(application), argc, argv);
    g_object_unref(application);
    return status;
}
