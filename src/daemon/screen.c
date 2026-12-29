/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "daemon/screen.h"

#include <gio/gio.h>

#define LOGIN_NAME "org.freedesktop.login1"
#define LOGIN_PATH "/org/freedesktop/login1"
#define LOGIN_MANAGER "org.freedesktop.login1.Manager"
#define LOGIN_SESSION "org.freedesktop.login1.Session"
#define OWN_SESSION LOGIN_PATH "/session/auto"
#define TIMEOUT_MS 2000

static GVariant *call(const char *path, const char *interface,
                      const char *method, GVariant *arguments,
                      const GVariantType *reply_type)
{
    GError *error = NULL;
    GVariant *reply = NULL;
    GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, &error);

    if (bus != NULL) {
        reply = g_dbus_connection_call_sync(
            bus, LOGIN_NAME, path, interface, method, arguments, reply_type,
            G_DBUS_CALL_FLAGS_NONE, TIMEOUT_MS, NULL, &error);
        g_object_unref(bus);
    } else if (arguments != NULL) {
        g_variant_unref(g_variant_ref_sink(arguments));
    }
    if (error != NULL) {
        g_printerr("logind %s: %s\n", method, error->message);
        g_error_free(error);
    }
    return reply;
}

static GVariant *session_property(const char *path, const char *name)
{
    GVariant *value = NULL;
    GVariant *reply = call(path, "org.freedesktop.DBus.Properties", "Get",
                           g_variant_new("(ss)", LOGIN_SESSION, name),
                           G_VARIANT_TYPE("(v)"));
    if (reply != NULL) {
        g_variant_get(reply, "(v)", &value);
        g_variant_unref(reply);
    }
    return value;
}

static bool session_is_locked(const char *path)
{
    GVariant *hint = session_property(path, "LockedHint");
    const bool locked = hint != NULL
        && g_variant_is_of_type(hint, G_VARIANT_TYPE_BOOLEAN)
        && g_variant_get_boolean(hint);

    g_clear_pointer(&hint, g_variant_unref);
    return locked;
}

/* A session on a text console has no screen lock to wait for. If the type is
 * unknown, the session counts as graphical. */
static bool session_is_graphical(const char *path)
{
    GVariant *type = session_property(path, "Type");
    bool graphical = true;

    if (type != NULL && g_variant_is_of_type(type, G_VARIANT_TYPE_STRING)) {
        const char *name = g_variant_get_string(type, NULL);
        graphical = !g_str_equal(name, "tty")
            && !g_str_equal(name, "unspecified");
    }
    g_clear_pointer(&type, g_variant_unref);
    return graphical;
}

bool guardian_screen_lock(bool all_sessions)
{
    GVariant *reply = all_sessions
        ? call(LOGIN_PATH, LOGIN_MANAGER, "LockSessions", NULL, NULL)
        : call(OWN_SESSION, LOGIN_SESSION, "Lock", NULL, NULL);
    const bool ok = reply != NULL;

    g_clear_pointer(&reply, g_variant_unref);
    return ok;
}

bool guardian_screen_is_locked(bool all_sessions)
{
    if (!all_sessions) {
        return session_is_locked(OWN_SESSION);
    }

    GVariant *reply = call(LOGIN_PATH, LOGIN_MANAGER, "ListSessions", NULL,
                           G_VARIANT_TYPE("(a(susso))"));
    if (reply == NULL) {
        return false;
    }
    bool locked = true;
    GVariantIter *sessions = NULL;
    const char *path = NULL;
    g_variant_get(reply, "(a(susso))", &sessions);
    while (locked
           && g_variant_iter_next(sessions, "(&su&s&s&o)", NULL, NULL, NULL,
                                  NULL, &path)) {
        locked = !session_is_graphical(path) || session_is_locked(path);
    }
    g_variant_iter_free(sessions);
    g_variant_unref(reply);
    return locked;
}
