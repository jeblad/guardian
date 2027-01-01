/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

/* Shows messages from Guardian in the message center of the desktop, and asks
 * the user for a response before soft locking. It runs in the session of the
 * user, without privileges, since the service cannot show anything itself.
 *
 * The question is shown by the extension for GNOME Shell if it is running, and
 * otherwise in the message center. */

#include "agent/history.h"
#include "agent/text.h"
#include "bus/names.h"
#include "core/process.h"
#include "core/question.h"

#include <gio/gdesktopappinfo.h>
#include <gio/gio.h>
#include <libintl.h>
#include <locale.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define _(text) gettext(text)
#define N_(text) (text)

#define NOTIFICATIONS_NAME "org.freedesktop.Notifications"
#define NOTIFICATIONS_PATH "/org/freedesktop/Notifications"
#define TIMEOUT_MS 2000

/* Where GNOME Shell looks for reasons not to lock the screen. */
#define LOCKDOWN_SCHEMA "org.gnome.desktop.lockdown"
#define LOCKDOWN_KEY "disable-lock-screen"
#define ACCOUNTS_NAME "org.freedesktop.Accounts"
#define PASSWORD_MODE_NONE 2

/* The session manager knows which programs keep the screen awake. */
#define SESSION_MANAGER_NAME "org.gnome.SessionManager"
#define SESSION_MANAGER_PATH "/org/gnome/SessionManager"
#define INHIBITOR_NAME SESSION_MANAGER_NAME ".Inhibitor"
#define INHIBIT_IDLE 8U
#define MAX_INHIBITORS 3 /* More do not fit in the message. */
#define MAX_REASON 60    /* Characters. */

/* When the desktop dims the screen, and how long the user has been inactive. */
#define SESSION_SCHEMA "org.gnome.desktop.session"
#define BLANK_KEY "idle-delay"
#define IDLE_NAME "org.gnome.Mutter.IdleMonitor"
#define IDLE_PATH "/org/gnome/Mutter/IdleMonitor/Core"

/* Values from the specification of desktop notifications. */
#define URGENCY_NORMAL 1
#define URGENCY_CRITICAL 2 /* Stays on the screen until it is dismissed. */
#define DISMISSED_BY_USER 2
#define DEFAULT_ACTION "default" /* A click on the message itself. */
#define TURN_ON_ACTION "turn-on" /* A button in the message. */

/* The extension shows a ring when this part of the time has passed. */
#define QUIET_PART 0.2
#define LOOK_UNKNOWN (-1.0) /* Until there is eye tracking. */

/* Gives a text of at most 240 characters. */
#define FORTUNE_COMMAND "fortune -s -n 240"
#define TEXT_MAX_BYTES 1024

/* How long an earlier message is shown. */
#define AGAIN_MS 30000

/* Browsing is not possible while there is a question, nor without the
 * extension. */
static const char INTERFACE[] =
    "<node><interface name='" GUARDIAN_AGENT_NAME "'>"
    "<property name='HasMessages' type='b' access='read'/>"
    "<method name='ShowLast'/>"
    "</interface></node>";

/* Each kind of message is shown at most once at a time. Keep the texts short: the
 * message center shows only one line of each. */
enum message {
    MESSAGE_KEY_STILL_CONNECTED,
    MESSAGE_TURNED_OFF,
    MESSAGE_LOCK_FAILED,
    MESSAGE_QUESTION,
    MESSAGE_COUNT
};

struct agent {
    GDBusConnection *session;
    GDBusProxy *service;
    const char *messages_dir;
    GDBusNodeInfo *node;
    struct guardian_history history;
    bool has_extension;
    bool has_messages;     /* As last announced. */
    guint32 earlier; /* The earlier message in the extension, or 0. */
    guint32 notice; /* The question in the extension, 0 if not shown there. */
    GSettings *session_settings;  /* NULL if the desktop has none. */
    bool has_idle;                /* The desktop tells about inactivity. */
    guint32 idle_watch;           /* 0 if there is none. */
    guint32 wait_seconds;         /* Of the watch. */
    guint64 deadline_ms;          /* Of the question, 0 if there is none. */
    const char *question_text;    /* As last shown. */
    guint32 shown[MESSAGE_COUNT]; /* Notification IDs, 0 if not shown. */
    guint connected;              /* Keys connected last time. */
    bool lock_failed;             /* As last reported by the service. */
    bool was_on;                  /* Whether Guardian was on last time. */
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
    /* Messages with an action stay until the user has seen them. */
    const bool important = message != MESSAGE_KEY_STILL_CONNECTED;
    const char *actions[] = {NULL, NULL, NULL};
    GVariantBuilder hints;

    if (message == MESSAGE_QUESTION) {
        actions[0] = DEFAULT_ACTION;
        actions[1] = _("Keep unlocked");
    } else if (message == MESSAGE_TURNED_OFF) {
        actions[0] = TURN_ON_ACTION;
        actions[1] = _("Turn On");
    }
    g_variant_builder_init(&hints, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&hints, "{sv}", "desktop-entry",
                          g_variant_new_string(GUARDIAN_SETTINGS_ID));
    g_variant_builder_add(
        &hints, "{sv}", "urgency",
        g_variant_new_byte(important ? URGENCY_CRITICAL : URGENCY_NORMAL));
    /* The body may be interpreted as markup, and contains names from outside. */
    char *safe_body = g_markup_escape_text(body, -1);
    GVariant *reply = notify(
        agent, "Notify",
        g_variant_new("(susss^asa{sv}i)", "Guardian", agent->shown[message],
                      "security-high", title, safe_body,
                      actions, &hints, important ? 0 : -1),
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
        while (g_variant_iter_next(&iterator, "(&s&s&s&sxbbb)", NULL, NULL,
                                   &name, NULL, NULL, &connected, NULL,
                                   NULL)) {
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

static guint64 now_ms(void)
{
    struct timespec now;

    if (clock_gettime(CLOCK_BOOTTIME, &now) != 0) {
        return 0;
    }
    return (guint64)now.tv_sec * 1000U + (guint64)now.tv_nsec / 1000000U;
}

/* Gives a text from our own file in the language of the user, or NULL if there is
 * none. The file has the same format as those of fortune. */
static char *read_message(const char *directory)
{
    const char *const *languages = g_get_language_names();
    char *contents = NULL;

    /* Only the preferred language, in its variants from specific to general.
     * Another language in the list may have a package for fortune. */
    const size_t prefix = strcspn(*languages, "_.@");
    const char *const preferred = *languages;
    for (; contents == NULL && *languages != NULL
           && strcspn(*languages, "_.@") == prefix
           && strncmp(*languages, preferred, prefix) == 0; languages++) {
        char *name = g_strconcat(*languages, ".txt", NULL);
        char *path = g_build_filename(directory, name, NULL);
        if (!g_file_get_contents(path, &contents, NULL, NULL)) {
            contents = NULL;
        }
        g_free(path);
        g_free(name);
    }
    if (contents == NULL) {
        return NULL;
    }
    char **texts = g_strsplit(contents, "\n%\n", -1);
    const guint count = g_strv_length(texts);
    char *text =
        count > 0 ? g_strdup(texts[g_random_int_range(0, (gint32)count)]) : NULL;
    g_strfreev(texts);
    g_free(contents);
    return text;
}

/* Returns the text if it can be shown, and otherwise frees it and returns NULL. */
static char *check_text(char *text)
{
    if (text == NULL) {
        return NULL;
    }
    const size_t length = strlen(text);
    if (text[strspn(text, " \t\n")] == '\0' || length > TEXT_MAX_BYTES
        || !g_utf8_validate(text, -1, NULL)) {
        g_free(text);
        return NULL;
    }
    return text;
}

/* Gives a text from the program fortune, or NULL if it is not installed. The
 * packages with texts in other languages are used by fortune itself. */
static char *read_fortune(void)
{
    char *text = NULL;
    int status = 0;

    if (!g_spawn_command_line_sync(FORTUNE_COMMAND, &text, NULL, &status,
                                   NULL)) {
        return NULL;
    }
    if (!g_spawn_check_wait_status(status, NULL)) {
        g_free(text);
        return NULL;
    }
    return text;
}

/* Returns the ID of the message, or 0 if the extension is not running. */
static guint32 show_in_extension(const struct agent *agent, const char *text,
                                 const char *hint, guint32 quiet, guint32 total,
                                 bool browse)
{
    /* TRANSLATORS: The dash that is usual in your language before the source of a
     * quotation, and before the replies in a dialog. */
    GVariant *parts = guardian_text_parse(text, _("—"));
    GVariant *reply = g_dbus_connection_call_sync(
        agent->session, GUARDIAN_NOTICE_NAME, GUARDIAN_NOTICE_PATH,
        GUARDIAN_NOTICE_NAME, "Show",
        g_variant_new("(@a(ss)sdduubbb)", parts, hint, LOOK_UNKNOWN,
                      LOOK_UNKNOWN, quiet, total, browse,
                      browse && guardian_history_has_previous(&agent->history),
                      browse && guardian_history_has_next(&agent->history)),
        G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NO_AUTO_START, TIMEOUT_MS,
        NULL, NULL);
    guint32 id = 0;

    if (reply != NULL) {
        g_variant_get(reply, "(u)", &id);
        g_variant_unref(reply);
    }
    return id;
}

/* Returns false if the extension is not running. */
static bool ask_in_extension(struct agent *agent)
{
    const guint64 now = now_ms();
    /* The ring is empty when the screen starts to dim. The message stays. */
    const guint64 end = agent->deadline_ms - GUARDIAN_DIMMING_SECONDS * 1000U;
    const guint32 total =
        now < end ? (guint32)MIN(end - now, G_MAXUINT32) : 0;
    char *text = check_text(read_message(agent->messages_dir));

    if (text == NULL) {
        text = check_text(read_fortune());
    }
    if (text == NULL) {
        text = g_strdup(agent->question_text);
    }
    agent->notice = show_in_extension(
        agent, text, _("Click here to keep the screen unlocked."),
        (guint32)(total * QUIET_PART), total, false);
    if (agent->notice != 0) {
        guardian_history_add(&agent->history, text);
    }
    g_free(text);
    return agent->notice != 0;
}

static bool can_browse(const struct agent *agent)
{
    return agent->has_extension && agent->deadline_ms == 0;
}

/* Tells the settings application whether there is something to show. */
static void announce_history(struct agent *agent)
{
    const bool has_messages = can_browse(agent) && agent->history.count > 0;
    GVariantBuilder changed;

    if (has_messages == agent->has_messages) {
        return;
    }
    agent->has_messages = has_messages;
    g_variant_builder_init(&changed, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&changed, "{sv}", "HasMessages",
                          g_variant_new_boolean(has_messages));
    g_dbus_connection_emit_signal(
        agent->session, NULL, GUARDIAN_AGENT_PATH,
        "org.freedesktop.DBus.Properties", "PropertiesChanged",
        g_variant_new("(sa{sv}as)", GUARDIAN_AGENT_NAME, &changed, NULL), NULL);
}

static bool show_earlier(struct agent *agent, const char *text)
{
    agent->earlier = text != NULL
        ? show_in_extension(agent, text, _("Click here to close."), AGAIN_MS,
                            AGAIN_MS, true) : 0;
    return agent->earlier != 0;
}

/* The only method is ShowLast. */
static void on_method_call(GDBusConnection *session, const char *sender,
                           const char *path, const char *interface,
                           const char *method, GVariant *arguments,
                           GDBusMethodInvocation *invocation, gpointer data)
{
    struct agent *agent = data;

    (void)session;
    (void)sender;
    (void)path;
    (void)interface;
    (void)method;
    (void)arguments;
    /* An earlier message must not take the place of a question. */
    if (can_browse(agent)
        && show_earlier(agent, guardian_history_last(&agent->history))) {
        g_dbus_method_invocation_return_value(invocation, NULL);
    } else {
        g_dbus_method_invocation_return_dbus_error(
            invocation, GUARDIAN_ERROR_FAILED, "There is no message to show");
    }
}

/* The user clicked on one of the arrows in an earlier message. */
static void on_browsed(GDBusConnection *session, const char *sender,
                       const char *path, const char *interface,
                       const char *signal, GVariant *arguments, gpointer data)
{
    struct agent *agent = data;
    guint32 id = 0;
    gboolean forward = FALSE;

    (void)session;
    (void)sender;
    (void)path;
    (void)interface;
    (void)signal;
    if (!g_variant_is_of_type(arguments, G_VARIANT_TYPE("(ub)"))) {
        return;
    }
    g_variant_get(arguments, "(ub)", &id, &forward);
    if (id != 0 && id == agent->earlier && can_browse(agent)) {
        show_earlier(agent, forward ? guardian_history_next(&agent->history)
                                    : guardian_history_previous(&agent->history));
    }
}

static GVariant *on_get_property(GDBusConnection *session, const char *sender,
                                 const char *path, const char *interface,
                                 const char *name, GError **error,
                                 gpointer data)
{
    const struct agent *agent = data;

    (void)session;
    (void)sender;
    (void)path;
    (void)interface;
    (void)name;
    (void)error;
    return g_variant_new_boolean(agent->has_messages);
}

/* Lets the settings application browse the messages. The agent has its other
 * tasks whether or not this works. */
static void export_history(struct agent *agent)
{
    static const GDBusInterfaceVTable functions = {
        .method_call = on_method_call,
        .get_property = on_get_property
    };

    agent->node = g_dbus_node_info_new_for_xml(INTERFACE, NULL);
    if (agent->node != NULL
        && g_dbus_connection_register_object(
               agent->session, GUARDIAN_AGENT_PATH, agent->node->interfaces[0],
               &functions, agent, NULL, NULL) != 0) {
        g_bus_own_name_on_connection(agent->session, GUARDIAN_AGENT_NAME,
                                     G_BUS_NAME_OWNER_FLAGS_NONE, NULL, NULL,
                                     NULL, NULL);
    }
}

static void show_question(struct agent *agent)
{
    if (!ask_in_extension(agent)) {
        /* Shown once and not updated, since that makes the message flicker.
         * Fortunes are too long for the message center. */
        show(agent, MESSAGE_QUESTION, agent->question_text,
             _("Click here to keep the screen unlocked."));
    }
}

static void withdraw_question(struct agent *agent)
{
    withdraw(agent, MESSAGE_QUESTION);
    if (agent->notice != 0) {
        g_dbus_connection_call(
            agent->session, GUARDIAN_NOTICE_NAME, GUARDIAN_NOTICE_PATH,
            GUARDIAN_NOTICE_NAME, "Cancel", g_variant_new("(u)", agent->notice),
            NULL, G_DBUS_CALL_FLAGS_NO_AUTO_START, TIMEOUT_MS, NULL, NULL,
            NULL);
        agent->notice = 0;
    }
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
    withdraw_question(agent);
    agent->deadline_ms = deadline;
    if (deadline != 0) {
        agent->question_text = pick_text(agent->question_text);
        show_question(agent);
    }
    announce_history(agent);
}

static void answer(struct agent *agent)
{
    /* The service withdraws the question if it accepts the answer. */
    withdraw_question(agent);
    g_dbus_proxy_call(agent->service, "Answer", NULL,
                      G_DBUS_CALL_FLAGS_NO_AUTO_START, TIMEOUT_MS, NULL, NULL,
                      NULL);
}

/* The message in the extension was closed. Only a click is an answer. */
static void on_notice_closed(GDBusConnection *session, const char *sender,
                             const char *path, const char *interface,
                             const char *signal, GVariant *arguments,
                             gpointer data)
{
    struct agent *agent = data;
    const char *reason = NULL;
    guint32 id = 0;

    (void)session;
    (void)sender;
    (void)path;
    (void)interface;
    (void)signal;
    if (!g_variant_is_of_type(arguments, G_VARIANT_TYPE("(us)"))) {
        return;
    }
    g_variant_get(arguments, "(u&s)", &id, &reason);
    if (id == 0 || id != agent->notice) {
        return;
    }
    agent->notice = 0;
    if (g_str_equal(reason, "clicked")) {
        answer(agent);
    }
}

static void on_extension_appeared(GDBusConnection *session, const char *name,
                                  const char *owner, gpointer data)
{
    struct agent *agent = data;

    (void)session;
    (void)name;
    (void)owner;
    agent->has_extension = true;
    announce_history(agent);
}

/* The extension may have been turned off while it showed the question. */
static void on_extension_vanished(GDBusConnection *session, const char *name,
                                  gpointer data)
{
    struct agent *agent = data;

    (void)session;
    (void)name;
    agent->has_extension = false;
    announce_history(agent);
    agent->notice = 0;
    if (agent->deadline_ms != 0 && agent->shown[MESSAGE_QUESTION] == 0) {
        show_question(agent);
    }
}

/* The user clicked on a message, or dismissed it. Both are an answer to the
 * question, since they show that the user is there. A message that disappears in
 * another way is not an answer. */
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
        if (id != 0 && id == agent->shown[MESSAGE_TURNED_OFF]
            && g_str_equal(action, TURN_ON_ACTION)) {
            /* The message is withdrawn when Guardian is on. */
            g_dbus_proxy_call(agent->service, "SetEnabled",
                              g_variant_new("(b)", TRUE),
                              G_DBUS_CALL_FLAGS_NO_AUTO_START, TIMEOUT_MS, NULL,
                              NULL, NULL);
        }
    } else if (g_str_equal(signal, "NotificationClosed")
               && g_variant_is_of_type(arguments, G_VARIANT_TYPE("(uu)"))) {
        g_variant_get(arguments, "(uu)", &id, &reason);
        answered = reason == DISMISSED_BY_USER;
    }
    if (!answered || id == 0 || id != agent->shown[MESSAGE_QUESTION]) {
        return;
    }
    answer(agent);
}

/* Guardian is turned off when the screen has been unlocked again. Whoever did it
 * may have been someone else, while the user was away. The user is therefore
 * told every time, as long as there is no camera to tell who it was. */
static void update_turned_off(struct agent *agent, bool on)
{
    if (on) {
        withdraw(agent, MESSAGE_TURNED_OFF);
    } else if (agent->was_on) {
        show(agent, MESSAGE_TURNED_OFF, _("Guardian was turned off"),
             _("Was this not you? Turn it on again."));
    }
    agent->was_on = on;
}

/* Returns NULL if the desktop has no such setting. */
static GSettings *open_settings(const char *name, const char *key)
{
    GSettingsSchemaSource *source = g_settings_schema_source_get_default();
    GSettingsSchema *schema = source != NULL
        ? g_settings_schema_source_lookup(source, name, TRUE) : NULL;
    GSettings *settings = NULL;

    if (schema == NULL) {
        return NULL;
    }
    if (g_settings_schema_has_key(schema, key)) {
        settings = g_settings_new_full(schema, NULL, NULL);
    }
    g_settings_schema_unref(schema);
    return settings;
}

/* Whether locking is turned off in the desktop, for example by an
 * administrator. */
static bool locking_is_disabled(void)
{
    GSettings *settings = open_settings(LOCKDOWN_SCHEMA, LOCKDOWN_KEY);
    const bool disabled =
        settings != NULL && g_settings_get_boolean(settings, LOCKDOWN_KEY);

    g_clear_object(&settings);
    return disabled;
}

static GVariant *call_idle(const struct agent *agent, const char *method,
                           GVariant *arguments, const char *type)
{
    GError *error = NULL;
    GVariant *reply = g_dbus_connection_call_sync(
        agent->session, IDLE_NAME, IDLE_PATH, IDLE_NAME, method, arguments,
        type != NULL ? G_VARIANT_TYPE(type) : NULL,
        G_DBUS_CALL_FLAGS_NO_AUTO_START, TIMEOUT_MS, NULL, &error);

    if (reply == NULL) {
        g_printerr("%s: %s\n", method, error->message);
        g_error_free(error);
    }
    return reply;
}

/* Waits for the user to be inactive, so long that the time to answer is over when
 * the desktop starts to dim the screen. */
static void update_idle_watch(struct agent *agent)
{
    GVariant *value =
        g_dbus_proxy_get_cached_property(agent->service, "AnswerSeconds");
    const bool known = value != NULL
        && g_variant_is_of_type(value, G_VARIANT_TYPE_UINT32);
    const guint32 answer = known ? g_variant_get_uint32(value) : 0;
    const guint32 blank = agent->session_settings != NULL
        ? g_settings_get_uint(agent->session_settings, BLANK_KEY) : 0;
    const guint32 wait = guardian_question_wait(blank, answer);

    g_clear_pointer(&value, g_variant_unref);
    if (!agent->has_idle || !known
        || (agent->idle_watch != 0 && wait == agent->wait_seconds)) {
        return;
    }
    if (agent->idle_watch != 0) {
        GVariant *reply = call_idle(agent, "RemoveWatch",
                                    g_variant_new("(u)", agent->idle_watch), NULL);
        g_clear_pointer(&reply, g_variant_unref);
        agent->idle_watch = 0;
    }
    GVariant *reply = call_idle(agent, "AddIdleWatch",
                                g_variant_new("(t)", (guint64)wait * 1000U),
                                "(u)");
    if (reply != NULL) {
        g_variant_get(reply, "(u)", &agent->idle_watch);
        g_variant_unref(reply);
        agent->wait_seconds = wait;
    }
}

/* The user has been inactive. The service knows whether to ask, and refuses if a
 * key is connected or the screen is locked. */
static void on_idle(GDBusConnection *session, const char *sender,
                    const char *path, const char *interface, const char *signal,
                    GVariant *arguments, gpointer data)
{
    const struct agent *agent = data;
    guint32 id = 0;

    (void)session;
    (void)sender;
    (void)path;
    (void)interface;
    (void)signal;
    if (!g_variant_is_of_type(arguments, G_VARIANT_TYPE("(u)"))) {
        return;
    }
    g_variant_get(arguments, "(u)", &id);
    if (id != 0 && id == agent->idle_watch) {
        g_dbus_proxy_call(agent->service, "AskIdle", NULL,
                          G_DBUS_CALL_FLAGS_NO_AUTO_START, TIMEOUT_MS, NULL,
                          NULL, NULL);
    }
}

static void on_idle_appeared(GDBusConnection *session, const char *name,
                             const char *owner, gpointer data)
{
    struct agent *agent = data;

    (void)session;
    (void)name;
    (void)owner;
    agent->has_idle = true;
    update_idle_watch(agent);
}

static void on_idle_vanished(GDBusConnection *session, const char *name,
                             gpointer data)
{
    struct agent *agent = data;

    (void)session;
    (void)name;
    agent->has_idle = false;
    agent->idle_watch = 0;
}

static void watch_inactivity(struct agent *agent)
{
    agent->session_settings = open_settings(SESSION_SCHEMA, BLANK_KEY);
    if (agent->session_settings != NULL) {
        g_signal_connect_swapped(agent->session_settings, "changed::" BLANK_KEY,
                                 G_CALLBACK(update_idle_watch), agent);
    }
    g_dbus_connection_signal_subscribe(
        agent->session, IDLE_NAME, IDLE_NAME, "WatchFired", IDLE_PATH, NULL,
        G_DBUS_SIGNAL_FLAGS_NONE, on_idle, agent, NULL);
    g_bus_watch_name_on_connection(
        agent->session, IDLE_NAME, G_BUS_NAME_WATCHER_FLAGS_NONE,
        on_idle_appeared, on_idle_vanished, agent, NULL);
}

/* GNOME Shell shows the lock screen for an account without a password, but
 * anyone can open it. */
static bool account_has_no_password(void)
{
    GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, NULL);
    GVariant *reply = NULL, *value = NULL;

    if (bus == NULL) {
        return false;
    }
    char *path = g_strdup_printf("/org/freedesktop/Accounts/User%u",
                                 (unsigned)getuid());
    reply = g_dbus_connection_call_sync(
        bus, ACCOUNTS_NAME, path, "org.freedesktop.DBus.Properties", "Get",
        g_variant_new("(ss)", ACCOUNTS_NAME ".User", "PasswordMode"),
        G_VARIANT_TYPE("(v)"), G_DBUS_CALL_FLAGS_NONE, TIMEOUT_MS, NULL, NULL);
    if (reply != NULL) {
        g_variant_get(reply, "(v)", &value);
        g_variant_unref(reply);
    }
    const bool none = value != NULL
        && g_variant_is_of_type(value, G_VARIANT_TYPE_INT32)
        && g_variant_get_int32(value) == PASSWORD_MODE_NONE;
    g_clear_pointer(&value, g_variant_unref);
    g_free(path);
    g_object_unref(bus);
    return none;
}

static GVariant *ask_session_manager(const struct agent *agent,
                                     const char *path, const char *interface,
                                     const char *method, const char *type)
{
    return g_dbus_connection_call_sync(
        agent->session, SESSION_MANAGER_NAME, path, interface, method, NULL,
        G_VARIANT_TYPE(type), G_DBUS_CALL_FLAGS_NO_AUTO_START, TIMEOUT_MS, NULL,
        NULL);
}

/* Returns a text about the program, cut to a length that can be shown, or an
 * empty one. Programs can write what they want here. */
static char *inhibitor_text(const struct agent *agent, const char *path,
                            const char *method)
{
    GVariant *reply =
        ask_session_manager(agent, path, INHIBITOR_NAME, method, "(s)");
    const char *text = "";

    if (reply != NULL) {
        g_variant_get(reply, "(&s)", &text);
    }
    char *cut = g_utf8_strlen(text, -1) > MAX_REASON
        ? g_utf8_substring(text, 0, MAX_REASON) : g_strdup(text);
    g_clear_pointer(&reply, g_variant_unref);
    return cut;
}

/* Gives the name that the user knows, or the ID if there is none. */
static char *program_name(const char *id)
{
    char *file = g_str_has_suffix(id, ".desktop")
        ? g_strdup(id) : g_strconcat(id, ".desktop", NULL);
    GDesktopAppInfo *info = g_desktop_app_info_new(file);
    char *name = g_strdup(
        info != NULL ? g_app_info_get_name(G_APP_INFO(info)) : id);

    g_clear_object(&info);
    g_free(file);
    return name;
}

static bool keeps_awake(const struct agent *agent, const char *path)
{
    GVariant *reply =
        ask_session_manager(agent, path, INHIBITOR_NAME, "GetFlags", "(u)");
    guint32 flags = 0;

    if (reply != NULL) {
        g_variant_get(reply, "(u)", &flags);
        g_variant_unref(reply);
    }
    return (flags & INHIBIT_IDLE) != 0;
}

/* Lists the programs that keep the screen awake, with the reasons they give.
 * Returns NULL if there are none. */
static char *list_inhibitors(const struct agent *agent)
{
    GVariant *reply =
        ask_session_manager(agent, SESSION_MANAGER_PATH, SESSION_MANAGER_NAME,
                            "GetInhibitors", "(ao)");
    GString *list = g_string_new(NULL);
    GVariantIter *paths = NULL;
    const char *path = NULL;
    int count = 0;

    if (reply != NULL) {
        g_variant_get(reply, "(ao)", &paths);
        while (count < MAX_INHIBITORS
               && g_variant_iter_next(paths, "&o", &path)) {
            if (!keeps_awake(agent, path)) {
                continue;
            }
            char *id = inhibitor_text(agent, path, "GetAppId");
            char *reason = inhibitor_text(agent, path, "GetReason");
            char *name = program_name(*id != '\0' ? id : _("Unknown program"));
            g_string_append_printf(list, "%s%s", count > 0 ? ", " : "", name);
            if (*reason != '\0') {
                g_string_append_printf(list, " (%s)", reason);
            }
            count++;
            g_free(name);
            g_free(reason);
            g_free(id);
        }
        g_variant_iter_free(paths);
        g_variant_unref(reply);
    }
    return g_string_free(list, count == 0);
}

static char *why_not_locked(const struct agent *agent)
{
    if (locking_is_disabled()) {
        return g_strdup(_("Locking is turned off in the desktop."));
    }
    if (account_has_no_password()) {
        return g_strdup(_("Your account has no password."));
    }
    char *programs = list_inhibitors(agent);
    if (programs == NULL) {
        return g_strdup(_("The desktop did not respond. Try Super+L."));
    }
    /* In GNOME 51, these programs only stop the desktop from locking by itself,
     * so do not claim that they are the cause. */
    char *text = g_strdup_printf(_("Kept awake by: %s"), programs);
    g_free(programs);
    return text;
}

static void update_lock_failed(GDBusProxy *service, struct agent *agent)
{
    GVariant *value = g_dbus_proxy_get_cached_property(service, "LockFailed");
    const bool failed = value != NULL
        && g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN)
        && g_variant_get_boolean(value);

    g_clear_pointer(&value, g_variant_unref);
    if (failed && !agent->lock_failed) {
        char *reason = why_not_locked(agent);
        show(agent, MESSAGE_LOCK_FAILED, _("The screen could not be locked"),
             reason);
        g_free(reason);
    } else if (!failed) {
        withdraw(agent, MESSAGE_LOCK_FAILED);
    }
    agent->lock_failed = failed;
}

static void on_change(GDBusProxy *service, struct agent *agent)
{
    GString *names = g_string_new(NULL);
    const guint connected = connected_keys(service, names);
    GVariant *enabled = g_dbus_proxy_get_cached_property(service, "Enabled");
    const bool known = enabled != NULL
        && g_variant_is_of_type(enabled, G_VARIANT_TYPE_BOOLEAN);
    /* When Guardian is off, no key matters. */
    const bool off = known && !g_variant_get_boolean(enabled);

    g_clear_pointer(&enabled, g_variant_unref);
    /* A service that is not running has not been turned off. */
    if (known) {
        update_turned_off(agent, !off);
    }
    update_question(service, agent);
    update_lock_failed(service, agent);
    update_idle_watch(agent);

    if (off) {
        withdraw(agent, MESSAGE_KEY_STILL_CONNECTED);
    } else if (connected > 0 && connected < agent->connected) {
        char *body = g_strdup_printf(
            _("Still connected: %s"), names->str);
        show(agent, MESSAGE_KEY_STILL_CONNECTED,
             _("The screen will not be locked"), body);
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
    static char *messages_dir = NULL;
    static const GOptionEntry options[] = {
        {"session-bus", 0, 0, G_OPTION_ARG_NONE, &session_bus,
         N_("Use a service started with --session-bus"), NULL},
        {"messages-dir", 0, 0, G_OPTION_ARG_FILENAME, &messages_dir,
         N_("Directory with texts for the questions"), N_("DIRECTORY")},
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
    agent.messages_dir =
        messages_dir != NULL ? messages_dir : GUARDIAN_MESSAGES_DIR;
    g_dbus_connection_signal_subscribe(
        agent.session, NOTIFICATIONS_NAME, NOTIFICATIONS_NAME, NULL,
        NOTIFICATIONS_PATH, NULL, G_DBUS_SIGNAL_FLAGS_NONE,
        on_notification_signal, &agent, NULL);

    g_dbus_connection_signal_subscribe(
        agent.session, GUARDIAN_NOTICE_NAME, GUARDIAN_NOTICE_NAME, "Closed",
        GUARDIAN_NOTICE_PATH, NULL, G_DBUS_SIGNAL_FLAGS_NONE, on_notice_closed,
        &agent, NULL);
    g_dbus_connection_signal_subscribe(
        agent.session, GUARDIAN_NOTICE_NAME, GUARDIAN_NOTICE_NAME, "Browsed",
        GUARDIAN_NOTICE_PATH, NULL, G_DBUS_SIGNAL_FLAGS_NONE, on_browsed, &agent,
        NULL);
    g_bus_watch_name_on_connection(
        agent.session, GUARDIAN_NOTICE_NAME, G_BUS_NAME_WATCHER_FLAGS_NONE,
        on_extension_appeared, on_extension_vanished, &agent, NULL);
    export_history(&agent);
    watch_inactivity(&agent);

    GMainLoop *loop = g_main_loop_new(NULL, FALSE);
    on_change(service, &agent);
    g_signal_connect(service, "g-properties-changed",
                     G_CALLBACK(on_properties_changed), &agent);
    g_signal_connect(service, "notify::g-name-owner",
                     G_CALLBACK(on_owner_changed), &agent);
    g_main_loop_run(loop);
    g_main_loop_unref(loop);
    guardian_history_clear(&agent.history);
    g_clear_object(&agent.session_settings);
    g_clear_pointer(&agent.node, g_dbus_node_info_unref);
    g_object_unref(service);
    g_object_unref(agent.session);
    return EXIT_SUCCESS;
}
