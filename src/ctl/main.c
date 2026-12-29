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

static int show_status(GDBusConnection *bus)
{
    gboolean enabled = FALSE, present = FALSE, armed = FALSE, dry_run = FALSE;
    guint32 grace = 0;
    const char *key_file = "";
    GVariant *reply = call(bus, "org.freedesktop.DBus.Properties", "GetAll",
                           g_variant_new("(s)", GUARDIAN_BUS_INTERFACE),
                           G_VARIANT_TYPE("(a{sv})"));
    if (reply == NULL) {
        return EXIT_FAILURE;
    }
    GVariant *values = g_variant_get_child_value(reply, 0);
    g_variant_lookup(values, "Enabled", "b", &enabled);
    g_variant_lookup(values, "KeyPresent", "b", &present);
    g_variant_lookup(values, "Armed", "b", &armed);
    g_variant_lookup(values, "DryRun", "b", &dry_run);
    g_variant_lookup(values, "GraceSeconds", "u", &grace);
    g_variant_lookup(values, "KeyFile", "&s", &key_file);

    if (!enabled) {
        g_print("%s\n", _("Guardian is turned off."));
    } else if (present) {
        g_print("%s\n", _("The key is present."));
    } else if (armed) {
        g_print("%s\n", _("The key is gone. The screen is about to be locked."));
    } else {
        g_print("%s\n", _("Waiting for the key. The screen is not locked until "
                          "the key has been present."));
    }
    if (dry_run) {
        g_print("%s\n", _("This is a dry run. The screen is never locked."));
    }
    g_print(_("Time before locking: %u seconds\n"), grace);
    g_print(_("Key file: %s\n"),
            key_file[0] != '\0' ? key_file : _("not configured"));
    g_variant_unref(values);
    g_variant_unref(reply);
    return EXIT_SUCCESS;
}

static int set(GDBusConnection *bus, const char *name, const char *text)
{
    const char *method = NULL;
    GVariant *arguments = NULL;
    guint64 number = 0;

    if (g_str_equal(name, "grace")) {
        if (g_ascii_string_to_unsigned(text, 10, 0, G_MAXUINT32, &number,
                                       NULL)) {
            method = "SetGraceSeconds";
            arguments = g_variant_new("(u)", (guint32)number);
        }
    } else if (g_str_equal(name, "key-file")) {
        if (g_utf8_validate(text, -1, NULL)) {
            method = "SetKeyFile";
            arguments = g_variant_new("(s)", text);
        }
    } else if (g_str_equal(name, "enabled")) {
        if (g_str_equal(text, "yes") || g_str_equal(text, "no")) {
            method = "SetEnabled";
            arguments = g_variant_new("(b)", g_str_equal(text, "yes"));
        }
    }
    if (method == NULL) {
        g_printerr("%s\n", _("The value is not valid."));
        return EXIT_FAILURE;
    }
    GVariant *reply = call(bus, GUARDIAN_BUS_INTERFACE, method, arguments, NULL);
    if (reply == NULL) {
        return EXIT_FAILURE;
    }
    g_variant_unref(reply);
    return EXIT_SUCCESS;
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
    int status = EXIT_FAILURE;

    setlocale(LC_ALL, "");
    bindtextdomain(GUARDIAN_TEXT_DOMAIN, GUARDIAN_LOCALE_DIR);
    bind_textdomain_codeset(GUARDIAN_TEXT_DOMAIN, "UTF-8");
    textdomain(GUARDIAN_TEXT_DOMAIN);

    GOptionContext *context = g_option_context_new(
        "status | set grace|key-file|enabled VALUE");
    g_option_context_add_main_entries(context, options, GUARDIAN_TEXT_DOMAIN);
    const bool parsed = g_option_context_parse(context, &argc, &argv, &error);
    g_option_context_free(context);
    if (!parsed) {
        g_printerr("%s\n", error->message);
        g_error_free(error);
        return EXIT_FAILURE;
    }
    const bool status_wanted = argc == 2 && g_str_equal(argv[1], "status");
    const bool set_wanted = argc == 4 && g_str_equal(argv[1], "set")
        && (g_str_equal(argv[2], "grace") || g_str_equal(argv[2], "key-file")
            || g_str_equal(argv[2], "enabled"));
    if (!status_wanted && !set_wanted) {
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
    status = status_wanted ? show_status(bus) : set(bus, argv[2], argv[3]);
    g_object_unref(bus);
    return status;
}
