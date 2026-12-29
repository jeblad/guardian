/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

/* Shows and changes the settings of the Guardian service. It needs no
 * privileges: the service decides whether a change is allowed. */

#include "bus/names.h"

#include <gio/gio.h>
#include <libintl.h>
#include <locale.h>
#include <stdbool.h>
#include <stdlib.h>

#define _(text) gettext(text)
#define N_(text) (text)

/* Long enough for the user to enter a password. */
#define TIMEOUT_MS 120000

static void print_error(GError *error)
{
    char *name = g_dbus_error_get_remote_error(error);

    if (g_strcmp0(name, GUARDIAN_ERROR_INVALID) == 0) {
        g_printerr("%s\n", _("The value is not valid."));
    } else if (g_strcmp0(name, GUARDIAN_ERROR_NOT_AUTHORIZED) == 0) {
        g_printerr("%s\n", _("The change was not authorized."));
    } else if (g_strcmp0(name, GUARDIAN_ERROR_FAILED) == 0) {
        g_printerr("%s\n", _("The service could not save the change."));
    } else if (g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_SERVICE_UNKNOWN)
               || g_error_matches(error, G_DBUS_ERROR,
                                  G_DBUS_ERROR_NAME_HAS_NO_OWNER)) {
        g_printerr("%s\n", _("The Guardian service is not running."));
    } else {
        g_dbus_error_strip_remote_error(error);
        g_printerr("%s\n", error->message);
    }
    g_free(name);
}

static GVariant *call(GDBusConnection *bus, const char *interface,
                      const char *method, GVariant *arguments,
                      const GVariantType *reply_type)
{
    GError *error = NULL;
    GVariant *reply = g_dbus_connection_call_sync(
        bus, GUARDIAN_BUS_NAME, GUARDIAN_BUS_PATH, interface, method, arguments,
        reply_type, G_DBUS_CALL_FLAGS_NO_AUTO_START, TIMEOUT_MS, NULL, &error);

    if (reply == NULL) {
        print_error(error);
        g_error_free(error);
    }
    return reply;
}

static GVariant *get_all(GDBusConnection *bus)
{
    GVariant *values = NULL;
    GVariant *reply = call(bus, "org.freedesktop.DBus.Properties", "GetAll",
                           g_variant_new("(s)", GUARDIAN_BUS_INTERFACE),
                           G_VARIANT_TYPE("(a{sv})"));
    if (reply != NULL) {
        values = g_variant_get_child_value(reply, 0);
        g_variant_unref(reply);
    }
    return values;
}

static void show_keys(GVariant *values)
{
    GVariantIter *keys = NULL;
    const char *id = NULL, *name = NULL, *serial = NULL;
    gint64 last_used = 0;
    gboolean connected = FALSE;

    if (!g_variant_lookup(values, "Keys", "a(sssxb)", &keys)) {
        return;
    }
    while (g_variant_iter_next(keys, "(&s&s&sxb)", &id, &name, &serial,
                               &last_used, &connected)) {
        GDateTime *time = g_date_time_new_from_unix_local(last_used);
        char *when = time != NULL ? g_date_time_format(time, "%x %H:%M") : NULL;
        g_print("  %s  %s  %s  %s\n", id, name, serial,
                connected ? _("Connected") : when != NULL ? when : "");
        g_free(when);
        g_clear_pointer(&time, g_date_time_unref);
    }
    g_variant_iter_free(keys);
}

static int show_status(GDBusConnection *bus)
{
    gboolean active = FALSE, present = FALSE, armed = FALSE, dry_run = FALSE;
    guint32 seconds = 0;
    GVariant *values = get_all(bus);

    if (values == NULL) {
        return EXIT_FAILURE;
    }
    g_variant_lookup(values, "MemoryKeys", "b", &active);
    g_variant_lookup(values, "KeyPresent", "b", &present);
    g_variant_lookup(values, "Armed", "b", &armed);
    g_variant_lookup(values, "DryRun", "b", &dry_run);
    g_variant_lookup(values, "HardLockSeconds", "u", &seconds);

    if (!active) {
        g_print("%s\n", _("Memory keys are turned off."));
    } else if (present) {
        g_print("%s\n", _("A memory key is connected."));
    } else if (armed) {
        g_print("%s\n", _("The key is gone. The screen is about to be locked."));
    } else {
        g_print("%s\n", _("Waiting for a memory key. The screen is not locked "
                          "until a key has been connected."));
    }
    if (dry_run) {
        g_print("%s\n", _("This is a dry run. The screen is never locked."));
    }
    g_print(_("Seconds before hard locking: %u\n"), seconds);
    g_print("%s\n", _("Memory keys:"));
    show_keys(values);
    g_variant_unref(values);
    return EXIT_SUCCESS;
}

static int show_drives(GDBusConnection *bus)
{
    GVariantIter *drives = NULL;
    const char *path = NULL, *label = NULL, *serial = NULL;
    GVariant *values = get_all(bus);

    if (values == NULL) {
        return EXIT_FAILURE;
    }
    if (g_variant_lookup(values, "Drives", "a(sss)", &drives)) {
        while (g_variant_iter_next(drives, "(&s&s&s)", &path, &label, &serial)) {
            g_print("%s  %s  %s\n", path, label, serial);
        }
        g_variant_iter_free(drives);
    }
    g_variant_unref(values);
    return EXIT_SUCCESS;
}

static GVariant *setting(const char *name, const char *text)
{
    guint64 number = 0;
    GVariantBuilder changes;

    g_variant_builder_init(&changes, G_VARIANT_TYPE("a{sv}"));
    if (g_str_equal(name, "hard-lock-seconds")
        && g_ascii_string_to_unsigned(text, 10, 0, G_MAXUINT32, &number,
                                      NULL)) {
        g_variant_builder_add(&changes, "{sv}", "HardLockSeconds",
                              g_variant_new_uint32((guint32)number));
    } else if (g_str_equal(name, "memory-keys")
               && (g_str_equal(text, "yes") || g_str_equal(text, "no"))) {
        g_variant_builder_add(&changes, "{sv}", "MemoryKeys",
                              g_variant_new_boolean(g_str_equal(text, "yes")));
    } else {
        g_variant_builder_clear(&changes);
        return NULL;
    }
    return g_variant_new("(a{sv})", &changes);
}

static int change(GDBusConnection *bus, const char *method, GVariant *arguments)
{
    if (arguments == NULL) {
        g_printerr("%s\n", _("The value is not valid."));
        return EXIT_FAILURE;
    }
    GVariant *reply =
        call(bus, GUARDIAN_BUS_INTERFACE, method, arguments, NULL);
    if (reply == NULL) {
        return EXIT_FAILURE;
    }
    g_variant_unref(reply);
    return EXIT_SUCCESS;
}

static bool valid_command(int count, char **words)
{
    for (int i = 0; i < count; i++) {
        if (!g_utf8_validate(words[i], -1, NULL)) {
            return false;
        }
    }
    return (count == 1 && (g_str_equal(words[0], "status")
                           || g_str_equal(words[0], "drives")))
        || (count == 2 && g_str_equal(words[0], "remove"))
        || (count == 3 && (g_str_equal(words[0], "set")
                           || g_str_equal(words[0], "add")
                           || g_str_equal(words[0], "rename")));
}

static int run(GDBusConnection *bus, char **words)
{
    if (g_str_equal(words[0], "status")) {
        return show_status(bus);
    }
    if (g_str_equal(words[0], "drives")) {
        return show_drives(bus);
    }
    if (g_str_equal(words[0], "set")) {
        return change(bus, "Change", setting(words[1], words[2]));
    }
    if (g_str_equal(words[0], "remove")) {
        return change(bus, "RemoveKey", g_variant_new("(s)", words[1]));
    }
    return change(bus, g_str_equal(words[0], "add") ? "AddKey" : "RenameKey",
                  g_variant_new("(ss)", words[1], words[2]));
}

int main(int argc, char **argv)
{
    static gboolean session_bus = FALSE;
    static const GOptionEntry options[] = {
        {"session-bus", 0, 0, G_OPTION_ARG_NONE, &session_bus,
         N_("Use a service started with --session-bus"), NULL},
        {NULL, 0, 0, G_OPTION_ARG_NONE, NULL, NULL, NULL}
    };
    GError *error = NULL;

    setlocale(LC_ALL, "");
    bindtextdomain(GUARDIAN_TEXT_DOMAIN, GUARDIAN_LOCALE_DIR);
    bind_textdomain_codeset(GUARDIAN_TEXT_DOMAIN, "UTF-8");
    textdomain(GUARDIAN_TEXT_DOMAIN);

    GOptionContext *context = g_option_context_new("COMMAND");
    g_option_context_set_summary(
        context,
        "  status\n"
        "  drives\n"
        "  add DRIVE NAME\n"
        "  rename ID NAME\n"
        "  remove ID\n"
        "  set memory-keys yes|no\n"
        "  set hard-lock-seconds SECONDS");
    g_option_context_add_main_entries(context, options, GUARDIAN_TEXT_DOMAIN);
    const bool parsed = g_option_context_parse(context, &argc, &argv, &error);
    g_option_context_free(context);
    if (!parsed) {
        g_printerr("%s\n", error->message);
        g_error_free(error);
        return EXIT_FAILURE;
    }
    if (!valid_command(argc - 1, argv + 1)) {
        g_printerr("%s", _("Unknown arguments. Try --help.\n"));
        return EXIT_FAILURE;
    }

    GDBusConnection *bus = g_bus_get_sync(
        session_bus ? G_BUS_TYPE_SESSION : G_BUS_TYPE_SYSTEM, NULL, &error);
    if (bus == NULL) {
        g_printerr("%s\n", error->message);
        g_error_free(error);
        return EXIT_FAILURE;
    }
    const int status = run(bus, argv + 1);
    g_object_unref(bus);
    return status;
}
