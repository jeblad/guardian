/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

/* Shows messages from Guardian in the message center of the desktop, and asks
 * the user for a response before soft locking. It runs in the session of the
 * user, without privileges, since the service cannot show anything itself. */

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

/* Values from the specification of desktop notifications. */
#define URGENCY_NORMAL 1
#define URGENCY_CRITICAL 2 /* Stays on the screen until it is dismissed. */
#define DISMISSED_BY_USER 2
#define DEFAULT_ACTION "default" /* A click on the message itself. */

/* Each kind of message is shown at most once at a time. */
enum message {
    MESSAGE_KEY_STILL_CONNECTED,
    MESSAGE_QUESTION,
    MESSAGE_COUNT
};

struct agent {
    GDBusConnection *session;
    GDBusProxy *service;
    guint64 deadline_ms;          /* Of the question, 0 if there is none. */
    const char *question_text;    /* As last shown. */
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
    const bool question = message == MESSAGE_QUESTION;
    const char *const actions[] = {DEFAULT_ACTION, _("Keep unlocked"), NULL};
    GVariantBuilder hints;

    g_variant_builder_init(&hints, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&hints, "{sv}", "desktop-entry",
                          g_variant_new_string(GUARDIAN_SETTINGS_ID));
    g_variant_builder_add(
        &hints, "{sv}", "urgency",
        g_variant_new_byte(question ? URGENCY_CRITICAL : URGENCY_NORMAL));
    /* The body may be interpreted as markup, and contains names from outside. */
    char *safe_body = g_markup_escape_text(body, -1);
    GVariant *reply = notify(
        agent, "Notify",
        g_variant_new("(susss^asa{sv}i)", "Guardian", agent->shown[message],
                      "security-high", title, safe_body,
                      question ? actions : actions + 2, &hints,
                      question ? 0 : -1),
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

/* Counts the connected keys, and gives a list of their names. */
static guint connected_keys(GDBusProxy *service, GString *names)
{
    GVariant *keys = g_dbus_proxy_get_cached_property(service, "Keys");
    GVariantIter iterator;
    const char *name = NULL;
    gboolean connected = FALSE;
    guint count = 0;

    if (keys != NULL
        && g_variant_is_of_type(keys, G_VARIANT_TYPE(GUARDIAN_KEYS_TYPE))) {
        g_variant_iter_init(&iterator, keys);
        while (g_variant_iter_next(&iterator, "(&s&s&s&sxbb)", NULL, NULL,
                                   &name, NULL, NULL, &connected, NULL)) {
            if (connected) {
                g_string_append_printf(names, "%s%s", count > 0 ? ", " : "",
                                       name);
                count++;
            }
        }
    }
    g_clear_pointer(&keys, g_variant_unref);
    return count;
}

/* Gives a text at random, but not the previous one again. */
static const char *pick_text(const char *previous)
{
    const char *const texts[] = {
        _("Is this chair still taken?"),
        _("Did the coffee machine win?"),
        _("I am starting to talk to myself here."),
        _("Are we thinking, or are we sleeping?"),
        _("It has gone awfully quiet.")
    };

    const guint count = G_N_ELEMENTS(texts);
    const guint chosen = (guint)g_random_int_range(0, (gint32)count);

    return texts[chosen] == previous ? texts[(chosen + 1) % count]
                                     : texts[chosen];
}

static void update_question(GDBusProxy *service, struct agent *agent)
{
    GVariant *question = g_dbus_proxy_get_cached_property(service, "Question");
    guint64 deadline = 0;

    if (question != NULL
        && g_variant_is_of_type(question,
                                G_VARIANT_TYPE(GUARDIAN_QUESTION_TYPE))) {
        g_variant_get(question, GUARDIAN_QUESTION_TYPE, NULL, &deadline);
    }
    g_clear_pointer(&question, g_variant_unref);
    if (deadline == agent->deadline_ms) {
        return;
    }
    withdraw(agent, MESSAGE_QUESTION);
    agent->deadline_ms = deadline;
    if (deadline != 0) {
        /* Shown once and not updated, since that makes the message flicker. */
        agent->question_text = pick_text(agent->question_text);
        show(agent, MESSAGE_QUESTION, agent->question_text,
             _("Click here to keep the screen unlocked."));
    }
}

/* The user clicked on a message, or dismissed it. Both show that the user is
 * there. A message that disappears in another way is not an answer. */
static void on_notification_signal(GDBusConnection *session, const char *sender,
                                   const char *path, const char *interface,
                                   const char *signal, GVariant *arguments,
                                   gpointer data)
{
    struct agent *agent = data;
    const char *action = NULL;
    guint32 id = 0, reason = 0;
    bool answered = false;

    (void)session;
    (void)sender;
    (void)path;
    (void)interface;
    if (g_str_equal(signal, "ActionInvoked")
        && g_variant_is_of_type(arguments, G_VARIANT_TYPE("(us)"))) {
        g_variant_get(arguments, "(u&s)", &id, &action);
        answered = g_str_equal(action, DEFAULT_ACTION);
    } else if (g_str_equal(signal, "NotificationClosed")
               && g_variant_is_of_type(arguments, G_VARIANT_TYPE("(uu)"))) {
        g_variant_get(arguments, "(uu)", &id, &reason);
        answered = reason == DISMISSED_BY_USER;
    }
    if (!answered || id == 0 || id != agent->shown[MESSAGE_QUESTION]) {
        return;
    }
    /* The service withdraws the question if it accepts the answer. */
    withdraw(agent, MESSAGE_QUESTION);
    g_dbus_proxy_call(agent->service, "Answer", NULL,
                      G_DBUS_CALL_FLAGS_NO_AUTO_START, TIMEOUT_MS, NULL, NULL,
                      NULL);
}

static void on_change(GDBusProxy *service, struct agent *agent)
{
    GString *names = g_string_new(NULL);
    const guint connected = connected_keys(service, names);

    update_question(service, agent);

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

    agent.service = service;
    g_dbus_connection_signal_subscribe(
        agent.session, NOTIFICATIONS_NAME, NOTIFICATIONS_NAME, NULL,
        NOTIFICATIONS_PATH, NULL, G_DBUS_SIGNAL_FLAGS_NONE,
        on_notification_signal, &agent, NULL);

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
