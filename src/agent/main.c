/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

/* Shows messages from Guardian in the message center of the desktop. It runs in
 * the session of the user, without privileges, since the service cannot show
 * anything itself. */

#include "bus/names.h"
#include "core/process.h"

#include <gio/gio.h>
#include <libintl.h>
#include <locale.h>
#include <stdbool.h>
#include <stdlib.h>

#define _(text) gettext(text)
#define N_(text) (text)

#define NOTIFICATIONS_NAME "org.freedesktop.Notifications"
#define NOTIFICATIONS_PATH "/org/freedesktop/Notifications"
#define TIMEOUT_MS 2000

/* Each kind of message is shown at most once at a time. */
enum message {
    MESSAGE_KEY_STILL_CONNECTED,
    MESSAGE_COUNT
};

struct agent {
    GDBusConnection *session;
    guint32 shown[MESSAGE_COUNT]; /* Notification IDs, 0 if not shown. */
    guint connected;              /* Keys connected last time. */
};

static GVariant *notify(struct agent *agent, const char *method,
                        GVariant *arguments, const GVariantType *reply_type)
{
    GError *error = NULL;
    GVariant *reply = g_dbus_connection_call_sync(
        agent->session, NOTIFICATIONS_NAME, NOTIFICATIONS_PATH,
        NOTIFICATIONS_NAME, method, arguments, reply_type,
        G_DBUS_CALL_FLAGS_NONE, TIMEOUT_MS, NULL, &error);

    if (reply == NULL) {
        g_printerr("%s: %s\n", method, error->message);
        g_error_free(error);
    }
    return reply;
}

/* Shows a message, or replaces it if it is already shown. */
static void show(struct agent *agent, enum message message, const char *title,
                 const char *body)
{
    GVariantBuilder hints;

    g_variant_builder_init(&hints, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&hints, "{sv}", "desktop-entry",
                          g_variant_new_string(GUARDIAN_SETTINGS_ID));
    /* The body may be interpreted as markup, and contains names from outside. */
    char *safe_body = g_markup_escape_text(body, -1);
    GVariant *reply = notify(
        agent, "Notify",
        g_variant_new("(susssasa{sv}i)", "Guardian", agent->shown[message],
                      "security-high", title, safe_body, NULL, &hints, -1),
        G_VARIANT_TYPE("(u)"));
    if (reply != NULL) {
        g_variant_get(reply, "(u)", &agent->shown[message]);
        g_variant_unref(reply);
    }
    g_free(safe_body);
}

/* Takes back a message that is no longer true. */
static void withdraw(struct agent *agent, enum message message)
{
    if (agent->shown[message] != 0) {
        GVariant *reply = notify(
            agent, "CloseNotification",
            g_variant_new("(u)", agent->shown[message]), NULL);
        g_clear_pointer(&reply, g_variant_unref);
        agent->shown[message] = 0;
    }
}

static bool is_on(GDBusProxy *service, const char *property)
{
    GVariant *value = g_dbus_proxy_get_cached_property(service, property);
    const bool on = value != NULL
        && g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN)
        && g_variant_get_boolean(value);

    g_clear_pointer(&value, g_variant_unref);
    return on;
}

/* Counts the connected keys that are used, and gives a list of their names. */
static guint connected_keys(GDBusProxy *service, GString *names)
{
    const bool memory = is_on(service, "MemoryKeys");
    const bool security = is_on(service, "SecurityKeys");
    GVariant *keys = g_dbus_proxy_get_cached_property(service, "Keys");
    GVariantIter iterator;
    const char *kind = NULL, *name = NULL;
    gboolean connected = FALSE;
    guint count = 0;

    if (keys != NULL
        && g_variant_is_of_type(keys, G_VARIANT_TYPE(GUARDIAN_KEYS_TYPE))) {
        g_variant_iter_init(&iterator, keys);
        while (g_variant_iter_next(&iterator, "(&s&s&s&sxbb)", &kind, NULL,
                                   &name, NULL, NULL, &connected, NULL)) {
            const bool used = g_str_equal(kind, GUARDIAN_KIND_MEMORY)
                ? memory : security;
            if (connected && used) {
                g_string_append_printf(names, "%s%s", count > 0 ? ", " : "",
                                       name);
                count++;
            }
        }
    }
    g_clear_pointer(&keys, g_variant_unref);
    return count;
}

static void on_change(GDBusProxy *service, struct agent *agent)
{
    GString *names = g_string_new(NULL);
    const guint connected = connected_keys(service, names);

    if (connected > 0 && connected < agent->connected) {
        char *body = g_strdup_printf(
            _("Still connected: %s. The screen will not be locked when you "
              "leave. Remove all keys to be safe."), names->str);
        show(agent, MESSAGE_KEY_STILL_CONNECTED,
             _("A key is still connected"), body);
        g_free(body);
    } else if (connected != agent->connected) {
        withdraw(agent, MESSAGE_KEY_STILL_CONNECTED);
    }
    agent->connected = connected;
    g_string_free(names, TRUE);
}

static void on_properties_changed(GDBusProxy *service, GVariant *changed,
                                  const char *const *invalidated, gpointer data)
{
    (void)changed;
    (void)invalidated;
    on_change(service, data);
}

static void on_owner_changed(GObject *service, GParamSpec *property,
                             gpointer data)
{
    (void)property;
    on_change(G_DBUS_PROXY(service), data);
}

int main(int argc, char **argv)
{
    static gboolean session_bus = FALSE;
    static const GOptionEntry options[] = {
        {"session-bus", 0, 0, G_OPTION_ARG_NONE, &session_bus,
         N_("Use a service started with --session-bus"), NULL},
        {NULL, 0, 0, G_OPTION_ARG_NONE, NULL, NULL, NULL}
    };
    const bool ready = guardian_process_restrict();
    struct agent agent = {0};
    GError *error = NULL;

    setlocale(LC_ALL, "");
    bindtextdomain(GUARDIAN_TEXT_DOMAIN, GUARDIAN_LOCALE_DIR);
    bind_textdomain_codeset(GUARDIAN_TEXT_DOMAIN, "UTF-8");
    textdomain(GUARDIAN_TEXT_DOMAIN);

    if (!ready) {
        g_printerr("%s", _("Could not restrict the process. Stopping.\n"));
        return EXIT_FAILURE;
    }
    GOptionContext *context = g_option_context_new(NULL);
    g_option_context_add_main_entries(context, options, GUARDIAN_TEXT_DOMAIN);
    const bool parsed = g_option_context_parse(context, &argc, &argv, &error);
    g_option_context_free(context);

    GDBusProxy *service = NULL;
    if (parsed) {
        agent.session = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, &error);
    }
    if (agent.session != NULL) {
        service = g_dbus_proxy_new_for_bus_sync(
            session_bus ? G_BUS_TYPE_SESSION : G_BUS_TYPE_SYSTEM,
            G_DBUS_PROXY_FLAGS_DO_NOT_AUTO_START, NULL, GUARDIAN_BUS_NAME,
            GUARDIAN_BUS_PATH, GUARDIAN_BUS_INTERFACE, NULL, &error);
    }
    if (service == NULL) {
        g_printerr("%s\n", error->message);
        g_error_free(error);
        g_clear_object(&agent.session);
        return EXIT_FAILURE;
    }

    GMainLoop *loop = g_main_loop_new(NULL, FALSE);
    on_change(service, &agent);
    g_signal_connect(service, "g-properties-changed",
                     G_CALLBACK(on_properties_changed), &agent);
    g_signal_connect(service, "notify::g-name-owner",
                     G_CALLBACK(on_owner_changed), &agent);
    g_main_loop_run(loop);
    g_main_loop_unref(loop);
    g_object_unref(service);
    g_object_unref(agent.session);
    return EXIT_SUCCESS;
}
