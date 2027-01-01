/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

/* The settings application. It needs no privileges and touches no files: the
 * service decides whether a change is allowed, and carries it out. */

#include "authors.h"
#include "app/help.h"
#include "app/preview.h"
#include "app/recovery.h"
#include "bus/names.h"
#include "daemon/settings.h"

#include <adwaita.h>
#include <gcr/gcr.h>
#include <libintl.h>
#include <locale.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

#define _(text) gettext(text)
#define N_(text) (text)

/* Long enough for the user to enter a password. */
#define TIMEOUT_MS 120000
/* How long to wait if another program is already asking for a password. */
#define PROMPT_TIMEOUT_SECONDS 30
/* For the controls only. The service has the final say. */
#define LENGTH_MAX 64
/* The value below the lowest valid one means that the length is not set. */
#define LENGTH_NOT_SET 4

#define ICON_KEY "guardian-key-symbolic"
#define ICON_KEY_AND_FILES "guardian-key-file-symbolic"

struct app;

/* A list of keys of one kind, or of other devices, with a plus sign and an
 * editor. */
struct key_group {
    struct app *app;
    const char *kind;     /* As in the lists from the service. */

    /* What the editor is open for: a registered key, or a new one. */
    char *edited_id;
    char *new_device;

    GtkWidget *group;
    GtkListBox *list;
    GtkWidget *add_row;
    GtkWidget *menu;
    GtkListBox *device_list;
    AdwEntryRow *editor;
    GtkWidget *trash;

    /* What a memory stick is used for. Only for memory keys. */
    GtkMenuButton *use;
    GtkListBox *use_list;
    bool only_key;
};

enum { MEMORY_KEYS, SECURITY_KEYS, CAMERAS, INPUTS, KEY_GROUPS };

/* A row for choosing how long to wait. */
struct time_choice {
    AdwComboRow *row;
    guint32 normal; /* Seconds. */
    /* The choice that was last shown by the program, and the exact time. It may
     * have been set from the command line, and is then shown as the nearest one. */
    guint shown;
    guint32 seconds;
};

enum { TIME_FAST, TIME_NORMAL, TIME_SLOW };

struct app {
    GDBusProxy *service;
    bool busy;     /* Waiting for the service to carry out a change. */
    bool updating; /* The controls are being set by the program. */

    /* The settings of the service, as last seen. */
    guint32 saved_seconds;
    guint32 saved_answer;
    guint32 saved_length; /* 0 if not set. */
    bool saved_pin_bits;
    bool loaded;
    GVariant *keys;
    GVariant *cameras;
    GVariant *inputs;
    GVariant *devices;

    struct key_group groups[KEY_GROUPS];
    struct guardian_recovery_row recovery;
    struct guardian_preview preview;

    GtkWindow *window;
    AdwToastOverlay *toasts;
    AdwToast *touch; /* Asks the user to touch the key, while it waits. */
    GtkWidget *status;
    struct time_choice hard_lock;
    struct time_choice answer;
    GtkWidget *defaults;
    GtkWidget *try_asking;
    GDBusProxy *agent; /* Shows earlier messages again. */
    GDBusProxy *notice; /* The extension, which knows what was used lately. */
    GtkWidget *show_last;
    AdwComboRow *pin_method;
    AdwSpinRow *password_length;
    GtkWidget *lock_group;
    AdwBanner *unsaved; /* Shown while there are changes to save. */
};

/* A device that can be registered, or a key. The texts belong to the list. */
struct device {
    const char *path, *label, *detail;
    gboolean has_pin;
};

/* Development only: use a service on the session bus, and show controls for
 * testing. */
static gboolean session_bus = FALSE;
static gboolean debug = FALSE;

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

/* After an upgrade, an older service may still be running. It does not have all
 * the settings, so nothing can be changed until it has been restarted. */
static bool is_compatible(const struct app *app)
{
    GVariant *length = service_value(app, "PasswordLength", "u");
    GVariant *question = service_value(app, "Question", GUARDIAN_QUESTION_TYPE);
    GVariant *enabled = service_value(app, "Enabled", "b");
    GVariant *keys = service_value(app, "Keys", GUARDIAN_KEYS_TYPE);
    GVariant *cameras = service_value(app, "Cameras", GUARDIAN_CAMERAS_TYPE);
    GVariant *inputs = service_value(app, "Inputs", GUARDIAN_INPUTS_TYPE);
    const bool compatible = length != NULL && question != NULL
        && enabled != NULL && keys != NULL && cameras != NULL && inputs != NULL;

    g_clear_pointer(&keys, g_variant_unref);
    g_clear_pointer(&cameras, g_variant_unref);
    g_clear_pointer(&inputs, g_variant_unref);
    g_clear_pointer(&length, g_variant_unref);
    g_clear_pointer(&question, g_variant_unref);
    g_clear_pointer(&enabled, g_variant_unref);
    return compatible;
}

static bool is_for_cameras(const struct key_group *group)
{
    return group == &group->app->groups[CAMERAS];
}

static bool is_for_inputs(const struct key_group *group)
{
    return group == &group->app->groups[INPUTS];
}

static guint32 chosen_time(const struct time_choice *choice)
{
    const guint selected = adw_combo_row_get_selected(choice->row);

    if (selected == choice->shown) {
        return choice->seconds;
    }
    switch (selected) {
    case TIME_FAST: return choice->normal / 2;
    case TIME_SLOW: return choice->normal * 2;
    default: return choice->normal;
    }
}

static void show_time(struct time_choice *choice, guint32 seconds)
{
    /* The limits are halfway between the choices. */
    choice->shown = seconds * 4 < choice->normal * 3 ? TIME_FAST
        : seconds * 2 < choice->normal * 3 ? TIME_NORMAL : TIME_SLOW;
    choice->seconds = seconds;
    adw_combo_row_set_selected(choice->row, choice->shown);
}

static guint32 chosen_length(const struct app *app)
{
    const guint32 length =
        (guint32)adw_spin_row_get_value(app->password_length);

    return length == LENGTH_NOT_SET ? 0 : length;
}

enum { PIN_IS_SHORT, PIN_HAS_BITS };

static bool chosen_pin_bits(const struct app *app)
{
    return adw_combo_row_get_selected(app->pin_method) == PIN_HAS_BITS;
}

static bool has_defaults(const struct app *app)
{
    return chosen_time(&app->hard_lock) == GUARDIAN_HARD_LOCK_DEFAULT
        && chosen_time(&app->answer) == GUARDIAN_ANSWER_DEFAULT;
}

static bool is_changed(const struct app *app)
{
    return chosen_time(&app->hard_lock) != app->saved_seconds
        || chosen_time(&app->answer) != app->saved_answer
        || chosen_length(app) != app->saved_length
        || chosen_pin_bits(app) != app->saved_pin_bits;
}

/* Finds the devices of the right kind. Returns how many there are, and fills in
 * the one with the given index, if any. */
static gsize find_device(const struct key_group *group, gsize index,
                         struct device *found)
{
    GVariantIter iterator;
    const char *kind = NULL;
    struct device device = {0};
    gsize count = 0;

    if (group->app->devices == NULL) {
        return 0;
    }
    g_variant_iter_init(&iterator, group->app->devices);
    while (g_variant_iter_next(&iterator, "(&s&s&s&sb)", &kind, &device.path,
                               &device.label, &device.detail,
                               &device.has_pin)) {
        if (g_strcmp0(kind, group->kind) == 0) {
            if (count == index) {
                *found = device;
            }
            count++;
        }
    }
    return count;
}

static void update_group(const struct key_group *group, bool usable)
{
    struct device device;
    const bool editing = group->edited_id != NULL || group->new_device != NULL;

    gtk_widget_set_sensitive(group->group, usable);
    /* The editor takes the place of the plus sign. */
    gtk_widget_set_visible(GTK_WIDGET(group->editor), editing);
    gtk_widget_set_visible(group->trash, group->edited_id != NULL);
    gtk_widget_set_visible(GTK_WIDGET(group->use),
                           group->edited_id != NULL
                               && g_str_equal(group->kind, GUARDIAN_KIND_MEMORY));
    gtk_widget_set_visible(group->add_row, !editing);
    gtk_widget_set_sensitive(group->add_row, find_device(group, 0, &device) > 0);
}

static void update_controls(struct app *app)
{
    const bool compatible = is_compatible(app);
    const bool usable = compatible && !app->busy;

    gtk_widget_set_sensitive(app->lock_group, usable);
    gtk_widget_set_sensitive(app->defaults, usable && !has_defaults(app));
    /* The test uses the saved settings. */
    if (app->try_asking != NULL) {
        gtk_widget_set_sensitive(app->try_asking,
                                 usable && !is_changed(app)
                                     && service_boolean(app, "Enabled"));
    }
    gtk_widget_set_visible(GTK_WIDGET(app->password_length),
                           !chosen_pin_bits(app));
    adw_banner_set_revealed(app->unsaved,
                            compatible && app->loaded && is_changed(app));
    gtk_widget_set_sensitive(GTK_WIDGET(app->unsaved), usable);
    for (int i = 0; i < KEY_GROUPS; i++) {
        update_group(&app->groups[i], usable);
    }
}

static void on_edited(struct app *app)
{
    if (!app->updating) {
        update_controls(app);
    }
}

static bool has_connected_key(const struct app *app, const char *wanted)
{
    GVariantIter keys;
    const char *kind;
    gboolean connected;

    if (app->keys == NULL) {
        return false;
    }
    g_variant_iter_init(&keys, app->keys);
    while (g_variant_iter_next(&keys, "(&s&s&s&sxbbb)", &kind, NULL, NULL, NULL,
                               NULL, &connected, NULL, NULL)) {
        if (connected && g_str_equal(kind, wanted)) {
            return true;
        }
    }
    return false;
}

static void add_source(GString *text, const char *source)
{
    g_string_append_printf(text, "%s%s", text->len > 0 ? " · " : "", source);
}

/* The devices the user has used lately, from the extension. */
static void add_inputs(const struct app *app, GString *text)
{
    const struct {
        const char *kind, *name;
    } names[] = {
        {"keyboard", _("Keyboard")},
        {"mouse", _("Mouse")},
        {"touchpad", _("Touchpad")},
        {"touchscreen", _("Touchscreen")},
    };
    GVariant *value = app->notice != NULL
        ? g_dbus_proxy_get_cached_property(app->notice, "Inputs") : NULL;

    if (value != NULL && g_variant_is_of_type(value, G_VARIANT_TYPE("as"))) {
        const char **kinds = g_variant_get_strv(value, NULL);
        for (size_t i = 0; i < G_N_ELEMENTS(names); i++) {
            if (g_strv_contains(kinds, names[i].kind)) {
                add_source(text, names[i].name);
            }
        }
        g_free(kinds);
    }
    g_clear_pointer(&value, g_variant_unref);
}

/* What keeps the screen unlocked, the most important first. */
static char *list_sources(const struct app *app)
{
    GString *sources = g_string_new(NULL);

    if (has_connected_key(app, GUARDIAN_KIND_SECURITY)) {
        add_source(sources, _("Security key"));
    }
    if (has_connected_key(app, GUARDIAN_KIND_MEMORY)) {
        add_source(sources, _("Memory key"));
    }
    add_inputs(app, sources);
    if (sources->len == 0) {
        /* Only the extension can tell which of them it is. */
        add_source(sources, _("Keyboard or mouse"));
    }
    /* TRANSLATORS: %s is a list, such as "Security key · Mouse". */
    char *text = g_strdup_printf(_("Kept unlocked by: %s"), sources->str);
    g_string_free(sources, TRUE);
    return text;
}

static void show_status(struct app *app)
{
    char *text;

    if (!is_running(app)) {
        text = g_strdup(_("The Guardian service is not running."));
    } else if (!is_compatible(app)) {
        text = g_strdup(_("The Guardian service must be restarted. It is an older "
                          "version than this application."));
    } else if (!service_boolean(app, "Enabled")) {
        text = g_strdup(_("Guardian is turned off."));
    } else if (service_boolean(app, "Armed")
               && !service_boolean(app, "KeyPresent")) {
        text = g_strdup(_("The key is gone. The screen is about to be locked."));
    } else {
        text = list_sources(app);
    }
    if (is_compatible(app) && service_boolean(app, "DryRun")) {
        char *both = g_strdup_printf(
            "%s\n%s", text, _("This is a dry run. The screen is never locked."));
        g_free(text);
        text = both;
    }
    guardian_help_label_set(app->status, text, "Are-You-Protected");
    g_free(text);
}

static void close_editor(struct key_group *group)
{
    g_clear_pointer(&group->edited_id, g_free);
    g_clear_pointer(&group->new_device, g_free);
    update_controls(group->app);
}

/* Shows what the edited key is used for. */
static void show_use(struct key_group *group)
{
    GVariantIter iterator;
    const char *id = NULL;
    gboolean only = FALSE;

    if (group->edited_id == NULL || group->app->keys == NULL) {
        return;
    }
    g_variant_iter_init(&iterator, group->app->keys);
    while (g_variant_iter_next(&iterator, "(&s&s&s&sxbbb)", NULL, &id, NULL,
                               NULL, NULL, NULL, NULL, &only)) {
        if (g_strcmp0(id, group->edited_id) == 0) {
            const char *text = only ? _("Used only as a key")
                                    : _("Used as a key and for files");
            group->only_key = only;
            gtk_menu_button_set_icon_name(group->use,
                                          only ? ICON_KEY : ICON_KEY_AND_FILES);
            gtk_widget_set_tooltip_text(GTK_WIDGET(group->use), text);
            gtk_accessible_update_property(GTK_ACCESSIBLE(group->use),
                                           GTK_ACCESSIBLE_PROPERTY_LABEL, text,
                                           -1);
        }
    }
}

static void open_editor(struct key_group *group, const char *id,
                        const char *device, const char *name)
{
    g_set_str(&group->edited_id, id);
    g_set_str(&group->new_device, device);
    adw_preferences_row_set_title(
        ADW_PREFERENCES_ROW(group->editor),
        is_for_cameras(group) ? _("Name of the camera")
            : is_for_inputs(group) ? _("Name of the device")
            : id != NULL ? _("Name of the key") : _("Name of the new key"));
    gtk_editable_set_text(GTK_EDITABLE(group->editor), name);
    show_use(group);
    update_controls(group->app);
    gtk_widget_grab_focus(GTK_WIDGET(group->editor));
    gtk_editable_select_region(GTK_EDITABLE(group->editor), 0, -1);
}

static void on_key_activated(AdwActionRow *row, gpointer data)
{
    struct key_group *group = data;
    const char *id = g_object_get_data(G_OBJECT(row), "id");

    /* The row that opened the editor also closes it. */
    if (g_strcmp0(id, group->edited_id) == 0) {
        close_editor(group);
        return;
    }
    open_editor(group, id, NULL,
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

static GtkWidget *key_row(struct key_group *group, const char *id,
                          const char *name, const char *detail, const char *use)
{
    char *subtitle = detail[0] != '\0'
        ? g_strdup_printf("%s · %s", detail, use) : g_strdup(use);
    GtkWidget *row = plain_row(name, subtitle);

    g_object_set_data_full(G_OBJECT(row), "id", g_strdup(id), g_free);
    g_signal_connect(row, "activated", G_CALLBACK(on_key_activated), group);
    g_free(subtitle);
    return row;
}

/* The last two rows are the plus sign and the editor. */
static void clear_rows(const struct key_group *group)
{
    GtkListBoxRow *old;

    while ((old = gtk_list_box_get_row_at_index(group->list, 0)) != NULL
           && GTK_WIDGET(old) != group->add_row) {
        gtk_list_box_remove(group->list, GTK_WIDGET(old));
    }
}

/* Whether the camera with this video device has its privacy shutter closed. This is
 * only known for the camera whose picture is shown. */
static bool is_closed(const struct app *app, const char *path)
{
    return app->preview.closed && g_strcmp0(path, app->preview.path) == 0;
}

static void show_cameras(struct key_group *group)
{
    GVariantIter iterator;
    const char *id = NULL, *name = NULL, *detail = NULL, *path = NULL;
    gboolean connected = FALSE;
    bool edited_exists = false;
    int position = 0;

    clear_rows(group);
    if (group->app->cameras == NULL) {
        return;
    }
    g_variant_iter_init(&iterator, group->app->cameras);
    while (g_variant_iter_next(&iterator, "(&s&s&sb&s)", &id, &name, &detail,
                               &connected, &path)) {
        char *state = connected && is_closed(group->app, path)
            ? g_strdup_printf("%s · %s", _("Connected"), _("Closed"))
            : g_strdup(connected ? _("Connected") : _("Not connected"));
        gtk_list_box_insert(group->list,
                            key_row(group, id, name, detail, state),
                            position++);
        g_free(state);
        edited_exists = edited_exists || g_strcmp0(id, group->edited_id) == 0;
    }
    if (group->edited_id != NULL && !edited_exists) {
        close_editor(group);
    }
}

static void show_inputs(struct key_group *group)
{
    GVariantIter iterator;
    const char *id = NULL, *name = NULL, *detail = NULL;
    gboolean connected = FALSE, keyboard = FALSE, mouse = FALSE;
    bool edited_exists = false;
    int position = 0;

    clear_rows(group);
    if (group->app->inputs == NULL) {
        return;
    }
    g_variant_iter_init(&iterator, group->app->inputs);
    while (g_variant_iter_next(&iterator, "(&s&s&sbbb)", &id, &name, &detail,
                               &connected, &keyboard, &mouse)) {
        char *state = g_strdup_printf(
            "%s · %s",
            keyboard && mouse ? _("Keyboard and mouse")
                : keyboard ? _("Keyboard") : _("Mouse"),
            connected ? _("Connected") : _("Not connected"));
        gtk_list_box_insert(group->list,
                            key_row(group, id, name, detail, state),
                            position++);
        g_free(state);
        edited_exists = edited_exists || g_strcmp0(id, group->edited_id) == 0;
    }
    if (group->edited_id != NULL && !edited_exists) {
        close_editor(group);
    }
}

static void on_shutter(gpointer data)
{
    struct app *app = data;

    show_cameras(&app->groups[CAMERAS]);
}

/* The camera in use is the first one on the list that is connected. */
static void show_picture(struct app *app)
{
    GVariantIter iterator;
    const char *name = NULL, *path = NULL;
    gboolean connected = FALSE;

    if (app->cameras != NULL && is_compatible(app)) {
        g_variant_iter_init(&iterator, app->cameras);
        while (!connected
               && g_variant_iter_next(&iterator, "(&s&s&sb&s)", NULL, &name,
                                      NULL, &connected, &path)) {
        }
    }
    if (!connected) {
        guardian_preview_show(&app->preview, NULL, false, NULL, NULL);
    } else if (!service_boolean(app, "Camera")) {
        guardian_preview_show(&app->preview, NULL, false, name,
                              _("The camera is turned off in the quick "
                                "settings."));
    } else {
        /* A simulated camera is a file. Only a test has that. */
        guardian_preview_show(&app->preview, path,
                              session_bus
                                  && !g_str_has_prefix(path, "/dev/"),
                              name, NULL);
    }
}

static void show_keys(struct key_group *group)
{
    GVariantIter iterator;
    const char *kind = NULL, *id = NULL, *name = NULL, *detail = NULL;
    gint64 last_used = 0;
    gboolean connected = FALSE, pin = FALSE;
    bool edited_exists = false;
    int position = 0;

    clear_rows(group);
    if (group->app->keys == NULL) {
        return;
    }
    g_variant_iter_init(&iterator, group->app->keys);
    while (g_variant_iter_next(&iterator, "(&s&s&s&sxbbb)", &kind, &id, &name,
                               &detail, &last_used, &connected, &pin, NULL)) {
        if (g_strcmp0(kind, group->kind) != 0) {
            continue;
        }
        char *use = describe_use(last_used, connected);
        if (g_str_equal(kind, GUARDIAN_KIND_SECURITY)) {
            /* What the key showed when it was registered. */
            char *text = g_strdup_printf("%s · %s",
                                         pin ? _("Verification")
                                             : _("Presence"), use);
            g_free(use);
            use = text;
        }
        gtk_list_box_insert(group->list,
                            key_row(group, id, name, detail, use),
                            position++);
        edited_exists = edited_exists || g_strcmp0(id, group->edited_id) == 0;
        g_free(use);
    }
    if (group->edited_id != NULL && !edited_exists) {
        close_editor(group);
    }
}

/* Finds the device that a new key is being made for. */
static bool find_new_device(const struct key_group *group,
                            struct device *device)
{
    for (gsize i = 0; i < find_device(group, i, device); i++) {
        if (g_strcmp0(device->path, group->new_device) == 0) {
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

static void show_recovery(struct app *app)
{
    GVariant *created = service_value(app, "RecoveryCreated", "x");

    guardian_recovery_update(&app->recovery,
                             is_compatible(app) ? app->service : NULL,
                             created != NULL ? g_variant_get_int64(created) : 0);
    g_clear_pointer(&created, g_variant_unref);
}

/* Shows the state of the service. Changes that the user has not saved yet are
 * left alone. */
static void refresh(struct app *app)
{
    GVariant *seconds = service_value(app, "HardLockSeconds", "u");
    GVariant *length = service_value(app, "PasswordLength", "u");
    GVariant *answer = service_value(app, "AnswerSeconds", "u");

    if (seconds != NULL && length != NULL && answer != NULL) {
        const bool edited = app->loaded && is_changed(app);
        app->saved_seconds = g_variant_get_uint32(seconds);
        app->saved_answer = g_variant_get_uint32(answer);
        app->saved_length = g_variant_get_uint32(length);
        app->saved_pin_bits = service_boolean(app, "PinBits");
        app->loaded = true;
        if (!edited) {
            app->updating = true;
            show_time(&app->hard_lock, app->saved_seconds);
            show_time(&app->answer, app->saved_answer);
            adw_spin_row_set_value(app->password_length,
                                   app->saved_length == 0
                                       ? LENGTH_NOT_SET : app->saved_length);
            adw_combo_row_set_selected(app->pin_method,
                                       app->saved_pin_bits ? PIN_HAS_BITS
                                                           : PIN_IS_SHORT);
            app->updating = false;
        }
    }
    g_clear_pointer(&seconds, g_variant_unref);
    g_clear_pointer(&answer, g_variant_unref);
    g_clear_pointer(&length, g_variant_unref);
    const bool new_keys =
        keep_value(&app->keys, service_value(app, "Keys", GUARDIAN_KEYS_TYPE));
    const bool new_cameras = keep_value(
        &app->cameras, service_value(app, "Cameras", GUARDIAN_CAMERAS_TYPE));
    const bool new_inputs = keep_value(
        &app->inputs, service_value(app, "Inputs", GUARDIAN_INPUTS_TYPE));
    const bool new_devices = keep_value(
        &app->devices, service_value(app, "Devices", GUARDIAN_DEVICES_TYPE));
    for (int i = 0; i < KEY_GROUPS; i++) {
        struct key_group *group = &app->groups[i];
        struct device device;
        if (is_for_cameras(group)) {
            if (new_cameras) {
                show_cameras(group);
            }
        } else if (is_for_inputs(group)) {
            if (new_inputs) {
                show_inputs(group);
            }
        } else if (new_keys) {
            show_keys(group);
        }
        /* Also when nothing has changed, since the change may have failed. */
        show_use(group);
        if (new_devices) {
            gtk_popover_popdown(GTK_POPOVER(group->menu));
        }
        if (group->new_device != NULL && !app->busy
            && !find_new_device(group, &device)) {
            close_editor(group);
        }
    }
    show_recovery(app);
    show_picture(app);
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
    } else if (g_strcmp0(name, GUARDIAN_ERROR_WRONG_PIN) == 0) {
        text = _("The PIN is wrong.");
    } else if (g_strcmp0(name, GUARDIAN_ERROR_LONG_PIN) == 0) {
        text = _("The PIN is as long as a password. Choose check bits, or leave "
                 "the PIN empty.");
    } else if (g_strcmp0(name, GUARDIAN_ERROR_UNKNOWN_LENGTH) == 0) {
        text = _("Set the minimum password length first, or leave the PIN "
                 "empty.");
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
    if (app->touch != NULL) {
        adw_toast_dismiss(app->touch);
        g_clear_object(&app->touch);
    }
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
    if (chosen_time(&app->hard_lock) != app->saved_seconds) {
        g_variant_builder_add(&changes, "{sv}", "HardLockSeconds",
                              g_variant_new_uint32(chosen_time(&app->hard_lock)));
    }
    if (chosen_time(&app->answer) != app->saved_answer) {
        g_variant_builder_add(&changes, "{sv}", "AnswerSeconds",
                              g_variant_new_uint32(chosen_time(&app->answer)));
    }
    if (chosen_length(app) != app->saved_length) {
        g_variant_builder_add(&changes, "{sv}", "PasswordLength",
                              g_variant_new_uint32(chosen_length(app)));
    }
    if (chosen_pin_bits(app) != app->saved_pin_bits) {
        g_variant_builder_add(&changes, "{sv}", "PinBits",
                              g_variant_new_boolean(chosen_pin_bits(app)));
    }
    call_service(app, "Change", g_variant_new("(a{sv})", &changes));
}

static void ask_for_touch(struct app *app)
{
    app->touch = g_object_ref(
        adw_toast_new(_("Touch the security key when it blinks")));
    adw_toast_set_timeout(app->touch, 0);
    adw_toast_overlay_add_toast(app->toasts, g_object_ref(app->touch));
}

/* A security key with a PIN, which is about to be registered. */
struct registration {
    struct app *app;
    GcrPrompt *prompt;
    char *path;
    char *name;
};

static void add_security_key(struct app *app, const char *path,
                             const char *name, const char *pin)
{
    ask_for_touch(app);
    call_service(app, "AddKey", g_variant_new("(sss)", path, name, pin));
}

/* Without a PIN from the user, nothing is registered. The user has cancelled if
 * there is no error. */
static void abandon_registration(struct registration *registration,
                                 GError *error)
{
    struct app *app = registration->app;

    app->busy = false;
    if (error != NULL) {
        g_printerr("%s\n", error->message);
        g_error_free(error);
        adw_toast_overlay_add_toast(
            app->toasts, adw_toast_new(_("Could not ask for the PIN.")));
    }
    refresh(app);
}

static void free_registration(struct registration *registration)
{
    if (registration->prompt != NULL) {
        gcr_system_prompt_close_async(GCR_SYSTEM_PROMPT(registration->prompt),
                                      NULL, NULL, NULL);
        g_object_unref(registration->prompt);
    }
    g_free(registration->path);
    g_free(registration->name);
    g_free(registration);
}

static void on_pin_entered(GObject *source, GAsyncResult *result, gpointer data)
{
    struct registration *registration = data;
    GError *error = NULL;
    /* Belongs to the prompt, which keeps it in memory that is not swapped. */
    const char *pin =
        gcr_prompt_password_finish(GCR_PROMPT(source), result, &error);

    if (pin != NULL) {
        add_security_key(registration->app, registration->path,
                         registration->name, pin);
    } else {
        abandon_registration(registration, error);
    }
    free_registration(registration);
}

static void on_prompt_open(GObject *source, GAsyncResult *result, gpointer data)
{
    struct registration *registration = data;
    GError *error = NULL;

    (void)source;
    registration->prompt = gcr_system_prompt_open_finish(result, &error);
    if (registration->prompt == NULL) {
        abandon_registration(registration, error);
        free_registration(registration);
        return;
    }
    char *description = g_strdup_printf(
        _("Enter the PIN of “%s”. Leave it empty to register the key with "
          "presence only."), registration->name);
    gcr_prompt_set_title(registration->prompt, "Guardian");
    gcr_prompt_set_message(registration->prompt, _("PIN of the security key"));
    gcr_prompt_set_description(registration->prompt, description);
    gcr_prompt_set_continue_label(registration->prompt, _("Register"));
    gcr_prompt_set_cancel_label(registration->prompt, _("Cancel"));
    gcr_prompt_password_async(registration->prompt, NULL, on_pin_entered,
                              registration);
    g_free(description);
}

/* The dialog belongs to the desktop and covers the screen, so that it is hard
 * for other programs to imitate or listen to. */
static void ask_for_pin(struct app *app, const char *path, const char *name)
{
    struct registration *registration = g_new0(struct registration, 1);

    registration->app = app;
    registration->path = g_strdup(path);
    registration->name = g_strdup(name);
    app->busy = true;
    gcr_system_prompt_open_async(PROMPT_TIMEOUT_SECONDS, NULL, on_prompt_open,
                                 registration);
}

/* The user pressed Return in the editor. */
static void on_editor_done(struct key_group *group)
{
    struct app *app = group->app;
    struct device device;
    char *name = g_strdup(gtk_editable_get_text(GTK_EDITABLE(group->editor)));

    if (group->edited_id != NULL) {
        call_service(app, "RenameKey",
                     g_variant_new("(ss)", group->edited_id, name));
    } else if (find_new_device(group, &device)) {
        if (group != &app->groups[SECURITY_KEYS]) {
            call_service(app, "AddKey",
                         g_variant_new("(sss)", device.path, name, ""));
        } else if (device.has_pin) {
            ask_for_pin(app, device.path, name);
        } else {
            add_security_key(app, device.path, name, "");
        }
    }
    close_editor(group);
    g_free(name);
}

static void on_trash(struct key_group *group)
{
    GVariant *arguments = g_variant_new("(s)", group->edited_id);

    close_editor(group);
    call_service(group->app, "RemoveKey", arguments);
}

/* The first row is for a stick that is only a key. */
static void on_use_chosen(struct key_group *group, GtkListBoxRow *row)
{
    const bool only_key = gtk_list_box_row_get_index(row) == 0;

    gtk_menu_button_popdown(group->use);
    if (group->edited_id != NULL && only_key != group->only_key) {
        call_service(group->app, "SetKeyOnly",
                     g_variant_new("(sb)", group->edited_id, only_key));
    }
}

static gboolean on_editor_key(GtkEventControllerKey *controller, guint key,
                              guint code, GdkModifierType modifiers,
                              gpointer data)
{
    struct key_group *group = data;

    (void)controller;
    (void)code;
    (void)modifiers;
    /* An open menu is closed first. */
    if (key != GDK_KEY_Escape || gtk_menu_button_get_active(group->use)) {
        return GDK_EVENT_PROPAGATE;
    }
    close_editor(group);
    return GDK_EVENT_STOP;
}

/* What is not a key already has a name that is good enough, so it is added at
 * once. */
static void add_device(struct key_group *group, const char *path,
                       const char *name)
{
    if (is_for_cameras(group) || is_for_inputs(group)) {
        call_service(group->app, "AddKey",
                     g_variant_new("(sss)", path, name, ""));
    } else {
        open_editor(group, NULL, path, name);
    }
}

static void on_device_activated(AdwActionRow *row, gpointer data)
{
    struct key_group *group = data;

    gtk_popover_popdown(GTK_POPOVER(group->menu));
    add_device(group, g_object_get_data(G_OBJECT(row), "path"),
               adw_preferences_row_get_title(ADW_PREFERENCES_ROW(row)));
}

/* With one suitable device, there is nothing to choose. With several, the user
 * has to choose first. */
static void on_add(struct key_group *group)
{
    struct device device;
    const gsize count = find_device(group, 0, &device);

    if (count == 1) {
        add_device(group, device.path, device.label);
        return;
    }
    gtk_list_box_remove_all(group->device_list);
    for (gsize i = 0; i < count; i++) {
        find_device(group, i, &device);
        GtkWidget *row = plain_row(device.label, device.detail);
        g_object_set_data_full(G_OBJECT(row), "path", g_strdup(device.path),
                               g_free);
        g_signal_connect(row, "activated", G_CALLBACK(on_device_activated),
                         group);
        gtk_list_box_append(group->device_list, row);
    }
    if (count > 0) {
        gtk_popover_popup(GTK_POPOVER(group->menu));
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

/* Right below the title, and not in the list, so that it is always visible. */
static GtkWidget *build_status(struct app *app)
{
    app->status = guardian_help_label_new();
    gtk_label_set_wrap(GTK_LABEL(app->status), TRUE);
    gtk_label_set_justify(GTK_LABEL(app->status), GTK_JUSTIFY_CENTER);
    gtk_widget_add_css_class(app->status, "guardian-status");
    gtk_widget_add_css_class(app->status, "caption");
    return app->status;
}

static void on_asked(GObject *source, GAsyncResult *result, gpointer data)
{
    struct app *app = data;
    GError *error = NULL;
    GVariant *reply =
        g_dbus_proxy_call_finish(G_DBUS_PROXY(source), result, &error);

    if (reply == NULL) {
        show_error(app, error);
        g_error_free(error);
    }
    g_clear_pointer(&reply, g_variant_unref);
}

static void on_try_asking(struct app *app)
{
    g_dbus_proxy_call(app->service, "Ask", NULL,
                      G_DBUS_CALL_FLAGS_NO_AUTO_START, TIMEOUT_MS, NULL,
                      on_asked, app);
}

static void add_time(struct app *app, GtkWidget *group,
                     struct time_choice *choice, const char *title,
                     const char *subtitle, guint32 normal)
{
    const char *const names[] = {
        [TIME_FAST] = _("Fast"),
        [TIME_NORMAL] = _("Normal"),
        [TIME_SLOW] = _("Slow"),
        NULL
    };
    GtkStringList *list = gtk_string_list_new(names);

    choice->normal = normal;
    choice->row = ADW_COMBO_ROW(adw_combo_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(choice->row), title);
    adw_action_row_set_subtitle(ADW_ACTION_ROW(choice->row), subtitle);
    adw_combo_row_set_model(choice->row, G_LIST_MODEL(list));
    g_object_unref(list);
    show_time(choice, normal);
    g_signal_connect_swapped(choice->row, "notify::selected",
                             G_CALLBACK(on_edited), app);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group),
                              GTK_WIDGET(choice->row));
}

static GtkWidget *build_lock_group(struct app *app)
{
    GtkWidget *group = adw_preferences_group_new();

    app->lock_group = group;
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group),
                                    _("Screen lock"));
    adw_preferences_group_set_description(
        ADW_PREFERENCES_GROUP(group),
        _("How long Guardian waits for you to come back, or to answer, before "
          "it locks the screen"));
    guardian_help_add_link(ADW_PREFERENCES_GROUP(group),
                           "When-the-Screen-Locks");
    add_time(app, group, &app->hard_lock, _("Hard locking"),
             _("Time to come back after you have left"),
             GUARDIAN_HARD_LOCK_DEFAULT);
    add_time(app, group, &app->answer, _("Time to answer"),
             _("Before the screen is dimmed and then locked"),
             GUARDIAN_ANSWER_DEFAULT);
    return group;
}

static void close_on_escape(struct key_group *group, GtkWidget *row)
{
    GtkEventController *keys = gtk_event_controller_key_new();

    /* Before the text field, so that Escape is not used up there. */
    gtk_event_controller_set_propagation_phase(keys, GTK_PHASE_CAPTURE);
    g_signal_connect(keys, "key-pressed", G_CALLBACK(on_editor_key), group);
    gtk_widget_add_controller(row, keys);
}

static void add_use(struct key_group *group, const char *icon,
                    const char *title, const char *subtitle)
{
    GtkWidget *row = plain_row(title, subtitle);

    adw_action_row_add_prefix(ADW_ACTION_ROW(row),
                              gtk_image_new_from_icon_name(icon));
    gtk_list_box_append(group->use_list, row);
}

/* The button shows what the stick is used for, and the menu the choices. */
static void build_use_button(struct key_group *group)
{
    GtkWidget *popover = gtk_popover_new();
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget *note = gtk_label_new(
        _("Applies from the next time the stick is inserted."));

    group->use_list = GTK_LIST_BOX(gtk_list_box_new());
    gtk_list_box_set_selection_mode(group->use_list, GTK_SELECTION_NONE);
    gtk_widget_add_css_class(GTK_WIDGET(group->use_list), "boxed-list");
    add_use(group, ICON_KEY, _("Only a key"),
            _("Ejected when it has been checked. Pull it out at any time."));
    add_use(group, ICON_KEY_AND_FILES, _("Key and files"),
            _("Stays open for your files. Eject it before you pull it out."));
    g_signal_connect_swapped(group->use_list, "row-activated",
                             G_CALLBACK(on_use_chosen), group);

    gtk_label_set_wrap(GTK_LABEL(note), TRUE);
    gtk_label_set_xalign(GTK_LABEL(note), 0);
    gtk_widget_add_css_class(note, "caption");
    gtk_widget_add_css_class(note, "dim-label");
    gtk_box_append(GTK_BOX(box), GTK_WIDGET(group->use_list));
    gtk_box_append(GTK_BOX(box), note);
    gtk_widget_set_size_request(box, 320, -1);
    gtk_popover_set_child(GTK_POPOVER(popover), box);

    group->use = GTK_MENU_BUTTON(gtk_menu_button_new());
    gtk_menu_button_set_popover(group->use, popover);
    gtk_widget_set_valign(GTK_WIDGET(group->use), GTK_ALIGN_CENTER);
    gtk_widget_add_css_class(GTK_WIDGET(group->use), "flat");
}

static void build_editor(struct key_group *group)
{
    group->editor = ADW_ENTRY_ROW(adw_entry_row_new());
    group->trash = gtk_button_new_from_icon_name("user-trash-symbolic");
    gtk_widget_set_tooltip_text(group->trash, is_for_cameras(group)
                                    ? _("Remove the camera")
                                    : is_for_inputs(group)
                                    ? _("Remove the device")
                                    : _("Remove the key"));
    gtk_widget_set_valign(group->trash, GTK_ALIGN_CENTER);
    gtk_widget_add_css_class(group->trash, "flat");
    g_signal_connect_swapped(group->trash, "clicked", G_CALLBACK(on_trash), group);
    build_use_button(group);
    adw_entry_row_add_suffix(group->editor, GTK_WIDGET(group->use));
    adw_entry_row_add_suffix(group->editor, group->trash);
    g_signal_connect_swapped(group->editor, "entry-activated",
                             G_CALLBACK(on_editor_done), group);
    close_on_escape(group, GTK_WIDGET(group->editor));
}

static void build_device_menu(struct key_group *group)
{
    group->menu = gtk_popover_new();
    group->device_list = GTK_LIST_BOX(gtk_list_box_new());
    gtk_list_box_set_selection_mode(group->device_list, GTK_SELECTION_NONE);
    gtk_widget_add_css_class(GTK_WIDGET(group->device_list), "boxed-list");
    gtk_widget_set_size_request(GTK_WIDGET(group->device_list), 320, -1);
    gtk_popover_set_child(GTK_POPOVER(group->menu),
                          GTK_WIDGET(group->device_list));
}

struct key_texts {
    const char *title, *description, *add;
};

static GtkWidget *build_keys_group(struct key_group *group,
                                   const struct key_texts *texts)
{
    GtkWidget *widget = adw_preferences_group_new();

    group->group = widget;
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(widget),
                                    texts->title);
    adw_preferences_group_set_description(
        ADW_PREFERENCES_GROUP(widget), texts->description);
    group->list = GTK_LIST_BOX(gtk_list_box_new());
    gtk_list_box_set_selection_mode(group->list, GTK_SELECTION_NONE);
    gtk_widget_add_css_class(GTK_WIDGET(group->list), "boxed-list");

    group->add_row = adw_button_row_new();
    adw_button_row_set_start_icon_name(ADW_BUTTON_ROW(group->add_row),
                                       "list-add-symbolic");
    gtk_widget_set_tooltip_text(group->add_row, texts->add);
    gtk_accessible_update_property(GTK_ACCESSIBLE(group->add_row),
                                   GTK_ACCESSIBLE_PROPERTY_LABEL,
                                   texts->add, -1);
    g_signal_connect_swapped(group->add_row, "activated", G_CALLBACK(on_add), group);
    build_editor(group);
    gtk_list_box_append(group->list, group->add_row);
    gtk_list_box_append(group->list, GTK_WIDGET(group->editor));

    /* The menu hangs below the list, whose last row is the plus sign. */
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    build_device_menu(group);
    if (is_for_cameras(group)) {
        group->app->preview.changed = on_shutter;
        group->app->preview.data = group->app;
        gtk_box_append(GTK_BOX(box),
                       guardian_preview_build(&group->app->preview,
                                              group->app->window));
    }
    gtk_box_append(GTK_BOX(box), GTK_WIDGET(group->list));
    gtk_box_append(GTK_BOX(box), group->menu);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(widget), box);
    return widget;
}

static gboolean on_show_length(AdwSpinRow *row, gpointer data)
{
    (void)data;
    if ((int)adw_spin_row_get_value(row) != LENGTH_NOT_SET) {
        return FALSE;
    }
    gtk_editable_set_text(GTK_EDITABLE(row), "");
    return TRUE;
}

/* How the login will tell a PIN from a password. */
static void add_pin_settings(struct app *app, AdwPreferencesGroup *group)
{
    const char *const methods[] = {
        [PIN_IS_SHORT] = _("Short length"),
        [PIN_HAS_BITS] = _("Check bits"),
        NULL
    };
    GtkStringList *list = gtk_string_list_new(methods);
    GtkWidget *rows = gtk_list_box_new();

    app->pin_method = ADW_COMBO_ROW(adw_combo_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(app->pin_method),
                                  _("Recognize a PIN by"));
    adw_action_row_set_subtitle(
        ADW_ACTION_ROW(app->pin_method),
        _("Check bits also work for long PINs, but reveal a little of the PIN. "
          "Applies to new keys."));
    adw_combo_row_set_model(app->pin_method, G_LIST_MODEL(list));
    g_object_unref(list);
    app->password_length = ADW_SPIN_ROW(
        adw_spin_row_new_with_range(LENGTH_NOT_SET, LENGTH_MAX, 1));
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(app->password_length),
                                  _("Minimum password length"));
    adw_action_row_set_subtitle(ADW_ACTION_ROW(app->password_length),
                                _("A PIN must be shorter than this"));
    g_signal_connect(app->password_length, "output",
                     G_CALLBACK(on_show_length), NULL);
    g_signal_connect_swapped(app->pin_method, "notify::selected",
                             G_CALLBACK(on_edited), app);
    g_signal_connect_swapped(app->password_length, "notify::value",
                             G_CALLBACK(on_edited), app);
    /* A list of its own, since the group would place single rows above the
     * keys. */
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(rows), GTK_SELECTION_NONE);
    gtk_widget_add_css_class(rows, "boxed-list");
    gtk_widget_set_margin_top(rows, 12);
    gtk_list_box_append(GTK_LIST_BOX(rows), GTK_WIDGET(app->pin_method));
    gtk_list_box_append(GTK_LIST_BOX(rows), GTK_WIDGET(app->password_length));
    adw_preferences_group_add(group, rows);
}

/* A box around each group shows what belongs together when the pointer is over
 * it. The negative margin keeps the contents where they would be without it. */
static const char group_style[] =
    ".guardian-group {"
    "  padding: 9px; margin: -9px; border-radius: 18px;"
    "  transition: background-color 200ms ease-out;"
    "}"
    ".guardian-group:hover {"
    "  background-color: alpha(currentColor, 0.07);"
    "}"
    ".guardian-status { padding: 3px 18px 9px; }"
    ".guardian-preview {"
    "  background-color: black; color: white; border-radius: 12px;"
    "}";

static void load_style(void)
{
    GtkCssProvider *provider = gtk_css_provider_new();

    gtk_css_provider_load_from_string(provider, group_style);
    gtk_style_context_add_provider_for_display(
        gdk_display_get_default(), GTK_STYLE_PROVIDER(provider),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);
}

static void add_group(AdwPreferencesPage *page, GtkWidget *group)
{
    gtk_widget_add_css_class(group, "guardian-group");
    adw_preferences_page_add(page, ADW_PREFERENCES_GROUP(group));
}

static void add_key_groups(struct app *app, AdwPreferencesPage *page)
{
    const struct key_texts memory = {
        _("Memory keys"),
        _("Ordinary memory sticks that you carry with you. The screen locks "
          "when you take out the last connected key"),
        _("Add a memory key")
    };
    const struct key_texts security = {
        _("Security keys"),
        _("FIDO2 and U2F keys that you carry with you. Guardian never resets "
          "them, or changes what is stored on them"),
        _("Add a security key")
    };
    const struct key_texts cameras = {
        _("Cameras"),
        _("The only cameras that Guardian may use to see that you are there. None "
          "is used for that yet, but check that the picture is there and the "
          "right way up"),
        _("Add a camera")
    };
    const struct key_texts inputs = {
        _("Keyboards and mice"),
        _("The only ones that will count as a sign that you are there. None does "
          "yet, and those that are not listed still work as usual"),
        _("Add a keyboard or mouse")
    };

    app->groups[MEMORY_KEYS] = (struct key_group){
        .app = app, .kind = GUARDIAN_KIND_MEMORY
    };
    app->groups[SECURITY_KEYS] = (struct key_group){
        .app = app, .kind = GUARDIAN_KIND_SECURITY
    };
    app->groups[CAMERAS] = (struct key_group){
        .app = app, .kind = GUARDIAN_KIND_CAMERA
    };
    app->groups[INPUTS] = (struct key_group){
        .app = app, .kind = GUARDIAN_KIND_INPUT
    };
    add_group(page, build_keys_group(&app->groups[CAMERAS], &cameras));
    /* build_window() places this one further down. */
    build_keys_group(&app->groups[INPUTS], &inputs);
    add_group(page, build_keys_group(&app->groups[SECURITY_KEYS], &security));
    add_group(page, build_keys_group(&app->groups[MEMORY_KEYS], &memory));
    guardian_help_add_link(
        ADW_PREFERENCES_GROUP(app->groups[MEMORY_KEYS].group), "Memory-Keys");
    guardian_help_add_link(
        ADW_PREFERENCES_GROUP(app->groups[SECURITY_KEYS].group),
        "Security-Keys");
    guardian_help_add_link(ADW_PREFERENCES_GROUP(app->groups[CAMERAS].group),
                           "Cameras");
    guardian_help_add_link(ADW_PREFERENCES_GROUP(app->groups[INPUTS].group),
                           "Keyboards-and-Mice");
    add_pin_settings(
        app, ADW_PREFERENCES_GROUP(app->groups[SECURITY_KEYS].group));
}

static void update_messages(struct app *app)
{
    GVariant *value = app->agent != NULL
        ? g_dbus_proxy_get_cached_property(app->agent, "HasMessages") : NULL;

    gtk_widget_set_sensitive(
        app->show_last,
        value != NULL && g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN)
            && g_variant_get_boolean(value));
    g_clear_pointer(&value, g_variant_unref);
}

static void on_agent_connected(GObject *source, GAsyncResult *result,
                               gpointer data)
{
    struct app *app = data;

    (void)source;
    /* Without the agent, the button stays insensitive. */
    app->agent = g_dbus_proxy_new_for_bus_finish(result, NULL);
    if (app->agent != NULL) {
        g_signal_connect_swapped(app->agent, "g-properties-changed",
                                 G_CALLBACK(update_messages), app);
        g_signal_connect_swapped(app->agent, "notify::g-name-owner",
                                 G_CALLBACK(update_messages), app);
        update_messages(app);
    }
}

static void on_notice_connected(GObject *source, GAsyncResult *result,
                                gpointer data)
{
    struct app *app = data;

    (void)source;
    app->notice = g_dbus_proxy_new_for_bus_finish(result, NULL);
    if (app->notice != NULL) {
        g_signal_connect_swapped(app->notice, "g-properties-changed",
                                 G_CALLBACK(show_status), app);
        g_signal_connect_swapped(app->notice, "notify::g-name-owner",
                                 G_CALLBACK(show_status), app);
        show_status(app);
    }
}

static void on_show_last(struct app *app)
{
    g_dbus_proxy_call(app->agent, "ShowLast", NULL,
                      G_DBUS_CALL_FLAGS_NO_AUTO_START, TIMEOUT_MS, NULL,
                      on_asked, app);
}

static GtkWidget *build_messages_group(struct app *app)
{
    GtkWidget *group = adw_preferences_group_new();
    GtkWidget *last = adw_action_row_new();

    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group),
                                    _("Messages"));
    adw_preferences_group_set_description(
        ADW_PREFERENCES_GROUP(group),
        _("Guardian shows a small joke or a quotation when it asks whether you "
          "are there. Click on it to answer"));
    guardian_help_add_link(ADW_PREFERENCES_GROUP(group), "Messages");

    app->show_last = gtk_button_new_with_label(_("Show"));
    gtk_widget_set_valign(app->show_last, GTK_ALIGN_CENTER);
    gtk_widget_set_sensitive(app->show_last, FALSE);
    g_signal_connect_swapped(app->show_last, "clicked",
                             G_CALLBACK(on_show_last), app);
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(last), _("Last message"));
    adw_action_row_set_subtitle(
        ADW_ACTION_ROW(last),
        _("Show it again if you did not finish reading, and browse the earlier "
          "ones"));
    adw_action_row_add_suffix(ADW_ACTION_ROW(last), app->show_last);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), last);

    if (!debug) {
        return group;
    }
    /* Only for testing: ask without waiting for the time to run out. */
    GtkWidget *test = adw_action_row_new();
    app->try_asking = gtk_button_new_with_label(_("Ask Now"));
    gtk_widget_set_valign(app->try_asking, GTK_ALIGN_CENTER);
    g_signal_connect_swapped(app->try_asking, "clicked",
                             G_CALLBACK(on_try_asking), app);
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(test),
                                  _("Test soft locking"));
    adw_action_row_set_subtitle(
        ADW_ACTION_ROW(test),
        _("The question is shown by guardian-agent. The screen is locked if you "
          "do not respond."));
    adw_action_row_add_suffix(ADW_ACTION_ROW(test), app->try_asking);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), test);
    return group;
}

static void on_about(struct app *app)
{
    AdwAboutDialog *about = ADW_ABOUT_DIALOG(adw_about_dialog_new());

    adw_about_dialog_set_application_icon(about, "guardian-symbolic");
    adw_about_dialog_set_application_name(about, "Guardian");
    adw_about_dialog_set_version(about, GUARDIAN_VERSION);
    adw_about_dialog_set_developer_name(about, authors[0]);
    adw_about_dialog_set_developers(about, (const char **)(uintptr_t)authors);
    /* Without a description or other links, the website is shown on the first
     * page, and there is no page with details. */
    adw_about_dialog_set_website(about, GUARDIAN_WEBSITE);
    adw_about_dialog_set_issue_url(about, GUARDIAN_WEBSITE "/issues");
    adw_about_dialog_set_copyright(about, "© 2026 John Erling Blad");
    adw_about_dialog_set_license_type(about, GTK_LICENSE_GPL_3_0_ONLY);
    /* TRANSLATORS: Your name, and optionally your address. One per line. Add
     * yourself below those who are already there, and never remove anyone. */
    const char *translators = _("translator-credits");
    if (!g_str_equal(translators, "translator-credits")) {
        adw_about_dialog_set_translator_credits(about, translators);
    }
    adw_dialog_present(ADW_DIALOG(about), GTK_WIDGET(app->window));
}

static GtkWidget *build_information_group(struct app *app)
{
    GtkWidget *group = adw_preferences_group_new();
    GtkWidget *about = adw_action_row_new();
    char *version = g_strdup_printf(_("Guardian version %s"), GUARDIAN_VERSION);

    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group),
                                    _("Information"));
    adw_preferences_group_set_description(
        ADW_PREFERENCES_GROUP(group),
        _("How Guardian protects this computer when you leave it, and what it "
          "cannot protect against"));
    guardian_help_add_link(ADW_PREFERENCES_GROUP(group), "Home");
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(about),
                                  _("About Guardian"));
    adw_action_row_set_subtitle(ADW_ACTION_ROW(about), version);
    adw_action_row_add_suffix(
        ADW_ACTION_ROW(about),
        gtk_image_new_from_icon_name("go-next-symbolic"));
    gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(about), TRUE);
    g_signal_connect_swapped(about, "activated", G_CALLBACK(on_about), app);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), about);
    g_free(version);
    return group;
}

/* The user sees the defaults first, and saves them like any other change. */
static void on_defaults(struct app *app)
{
    show_time(&app->hard_lock, GUARDIAN_HARD_LOCK_DEFAULT);
    show_time(&app->answer, GUARDIAN_ANSWER_DEFAULT);
    /* The choices may look the same, and only the exact times differ. */
    on_edited(app);
}

static GtkWidget *build_defaults_group(struct app *app)
{
    GtkWidget *group = adw_preferences_group_new();
    GtkWidget *row = adw_action_row_new();

    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group),
                                    _("Defaults"));
    adw_preferences_group_set_description(
        ADW_PREFERENCES_GROUP(group),
        _("Fills in the default times for the screen lock, for you to save. "
          "Keys and the recovery code are kept"));
    guardian_help_add_link(ADW_PREFERENCES_GROUP(group),
                           "Back-to-the-Defaults");
    app->defaults = gtk_button_new_with_label(_("Defaults"));
    gtk_widget_set_valign(app->defaults, GTK_ALIGN_CENTER);
    gtk_widget_add_css_class(app->defaults, "destructive-action");
    g_signal_connect_swapped(app->defaults, "clicked", G_CALLBACK(on_defaults),
                             app);
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row),
                                  _("Restore the screen lock to defaults"));
    adw_action_row_add_suffix(ADW_ACTION_ROW(row), app->defaults);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group), row);
    return group;
}

static void build_window(struct app *app, GtkApplication *application)
{
    GtkWidget *window = adw_application_window_new(application);
    AdwNavigationView *pages = guardian_help_view_new();
    GtkWidget *view = adw_toolbar_view_new();
    GtkWidget *page = adw_preferences_page_new();
    GtkWidget *toasts = adw_toast_overlay_new();
    AdwPreferencesPage *groups = ADW_PREFERENCES_PAGE(page);

    load_style();
    app->window = GTK_WINDOW(window);
    app->toasts = ADW_TOAST_OVERLAY(toasts);
    app->unsaved = ADW_BANNER(adw_banner_new(
        _("The settings have been changed and must be saved.")));
    adw_banner_set_button_label(app->unsaved, _("_Save"));
    adw_banner_set_button_style(app->unsaved, ADW_BANNER_BUTTON_SUGGESTED);
    g_signal_connect_swapped(app->unsaved, "button-clicked",
                             G_CALLBACK(on_save), app);

    add_key_groups(app, groups);
    add_group(groups, guardian_recovery_build(&app->recovery, app->toasts));
    /* The least reliable signs of life come after everything else. */
    add_group(groups, app->groups[INPUTS].group);
    add_group(groups, build_lock_group(app));
    add_group(groups, build_messages_group(app));
    add_group(groups, build_information_group(app));
    add_group(groups, build_defaults_group(app));
    adw_toast_overlay_set_child(app->toasts, page);
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(view),
                                 guardian_help_header_new());
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(view), build_status(app));
    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(view),
                                 GTK_WIDGET(app->unsaved));
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(view), toasts);

    gtk_window_set_title(app->window, "Guardian");
    gtk_window_set_default_size(app->window, 560, 760);
    adw_navigation_view_add(pages, adw_navigation_page_new(view, "Guardian"));
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(window),
                                       GTK_WIDGET(pages));
}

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
        g_dbus_proxy_new_for_bus(
            G_BUS_TYPE_SESSION, G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START, NULL,
            GUARDIAN_AGENT_NAME, GUARDIAN_AGENT_PATH, GUARDIAN_AGENT_NAME, NULL,
            on_agent_connected, app);
        g_dbus_proxy_new_for_bus(
            G_BUS_TYPE_SESSION, G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START, NULL,
            GUARDIAN_NOTICE_NAME, GUARDIAN_NOTICE_PATH, GUARDIAN_NOTICE_NAME,
            NULL, on_notice_connected, app);
    }
    gtk_window_present(app->window);
}

int main(int argc, char **argv)
{
    static const GOptionEntry options[] = {
        {"session-bus", 0, 0, G_OPTION_ARG_NONE, &session_bus,
         N_("Use a service started with --session-bus"), NULL},
        {"debug", 0, 0, G_OPTION_ARG_NONE, &debug,
         N_("Show controls for testing"), NULL},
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
