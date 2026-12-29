/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

/* The Guardian service. It watches the key, locks the screen, and is the only
 * program that reads and writes the settings. */

#include "bus/names.h"
#include "core/process.h"
#include "daemon/monitor.h"
#include "daemon/settings.h"
#include "token/token.h"

#include <gio/gio.h>
#include <libintl.h>
#include <locale.h>
#include <polkit/polkit.h>
#include <stdbool.h>
#include <stdlib.h>

#define _(text) gettext(text)
#define N_(text) (text)

#define POLL_INTERVAL_MS 500U
#define DEFAULT_STATE_DIR "/var/lib/guardian"

static const char interface_xml[] =
    "<node><interface name='" GUARDIAN_BUS_INTERFACE "'>"
    "<property name='Enabled' type='b' access='read'/>"
    "<property name='GraceSeconds' type='u' access='read'/>"
    "<property name='KeyFile' type='s' access='read'/>"
    "<property name='KeyPresent' type='b' access='read'/>"
    "<property name='Armed' type='b' access='read'/>"
    "<property name='DryRun' type='b' access='read'/>"
    "<method name='SetEnabled'><arg type='b' direction='in'/></method>"
    "<method name='SetGraceSeconds'><arg type='u' direction='in'/></method>"
    "<method name='SetKeyFile'><arg type='s' direction='in'/></method>"
    "</interface></node>";

struct service {
    struct guardian_monitor monitor;
    char *settings_path;
    GDBusNodeInfo *node;
    GDBusConnection *bus;
    GMainLoop *loop;
    bool session_bus;
    bool failed;
};

struct change {
    struct service *service;
    GDBusMethodInvocation *invocation;
};

static GVariant *get_property(GDBusConnection *bus, const char *sender,
                              const char *path, const char *interface,
                              const char *name, GError **error, gpointer data)
{
    const struct service *service = data;
    const struct guardian_monitor *monitor = &service->monitor;

    (void)bus;
    (void)sender;
    (void)path;
    (void)interface;
    if (g_str_equal(name, "Enabled")) {
        return g_variant_new_boolean(monitor->settings.enabled);
    }
    if (g_str_equal(name, "GraceSeconds")) {
        return g_variant_new_uint32(monitor->settings.grace_seconds);
    }
    if (g_str_equal(name, "KeyFile")) {
        return g_variant_new_string(monitor->settings.key_file);
    }
    if (g_str_equal(name, "KeyPresent")) {
        return g_variant_new_boolean(monitor->key_present);
    }
    if (g_str_equal(name, "Armed")) {
        return g_variant_new_boolean(monitor->watch.armed);
    }
    if (g_str_equal(name, "DryRun")) {
        return g_variant_new_boolean(monitor->dry_run);
    }
    g_set_error(error, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_PROPERTY,
                "Unknown property");
    return NULL;
}

static void announce_change(const struct service *service)
{
    static const char *const names[] = {"Enabled", "GraceSeconds", "KeyFile",
                                        "KeyPresent", "Armed", "DryRun"};
    GVariantBuilder changed;

    if (service->bus == NULL) {
        return;
    }
    g_variant_builder_init(&changed, G_VARIANT_TYPE("a{sv}"));
    for (size_t i = 0; i < G_N_ELEMENTS(names); i++) {
        g_variant_builder_add(&changed, "{sv}", names[i],
                              get_property(NULL, NULL, NULL, NULL, names[i],
                                           NULL, (gpointer)(uintptr_t)service));
    }
    g_dbus_connection_emit_signal(
        service->bus, NULL, GUARDIAN_BUS_PATH,
        "org.freedesktop.DBus.Properties", "PropertiesChanged",
        g_variant_new("(sa{sv}as)", GUARDIAN_BUS_INTERFACE, &changed, NULL),
        NULL);
}

/* Checks, saves and applies one change, in that order. */
static void make_change(struct service *service,
                        GDBusMethodInvocation *invocation)
{
    const char *method = g_dbus_method_invocation_get_method_name(invocation);
    GVariant *arguments = g_dbus_method_invocation_get_parameters(invocation);
    struct guardian_settings settings = service->monitor.settings;
    bool valid = false;

    if (g_str_equal(method, "SetEnabled")) {
        gboolean enabled = TRUE;
        g_variant_get(arguments, "(b)", &enabled);
        settings.enabled = enabled;
        valid = true;
    } else if (g_str_equal(method, "SetGraceSeconds")) {
        guint32 seconds = 0;
        g_variant_get(arguments, "(u)", &seconds);
        valid = guardian_settings_set_grace(&settings, seconds);
    } else if (g_str_equal(method, "SetKeyFile")) {
        const char *key_file = NULL;
        g_variant_get(arguments, "(&s)", &key_file);
        valid = guardian_settings_set_key_file(&settings, key_file);
    }

    if (!valid) {
        g_dbus_method_invocation_return_dbus_error(
            invocation, GUARDIAN_ERROR_INVALID, "Invalid value");
        return;
    }
    if (!guardian_settings_save(service->settings_path, &settings)) {
        g_dbus_method_invocation_return_dbus_error(
            invocation, GUARDIAN_ERROR_FAILED, "Could not save the settings");
        return;
    }
    guardian_monitor_apply(&service->monitor, &settings);
    announce_change(service);
    g_dbus_method_invocation_return_value(invocation, NULL);
}

static void on_authorization(GObject *source, GAsyncResult *result,
                             gpointer data)
{
    struct change *change = data;
    PolkitAuthorizationResult *answer =
        polkit_authority_check_authorization_finish(POLKIT_AUTHORITY(source),
                                                    result, NULL);

    if (answer != NULL
        && polkit_authorization_result_get_is_authorized(answer)) {
        make_change(change->service, change->invocation);
    } else {
        g_dbus_method_invocation_return_dbus_error(
            change->invocation, GUARDIAN_ERROR_NOT_AUTHORIZED,
            "Not authorized");
    }
    g_clear_object(&answer);
    g_free(change);
}

static void on_method_call(GDBusConnection *bus, const char *sender,
                           const char *path, const char *interface,
                           const char *method, GVariant *arguments,
                           GDBusMethodInvocation *invocation, gpointer data)
{
    struct service *service = data;

    (void)bus;
    (void)path;
    (void)interface;
    (void)method;
    (void)arguments;
    if (service->session_bus) {
        /* Development only: everything runs as the same user. */
        make_change(service, invocation);
        return;
    }

    PolkitAuthority *authority = polkit_authority_get_sync(NULL, NULL);
    if (authority == NULL) {
        g_dbus_method_invocation_return_dbus_error(
            invocation, GUARDIAN_ERROR_NOT_AUTHORIZED, "polkit is unavailable");
        return;
    }
    struct change *change = g_new0(struct change, 1);
    change->service = service;
    change->invocation = invocation;
    PolkitSubject *subject = polkit_system_bus_name_new(sender);
    polkit_authority_check_authorization(
        authority, subject, GUARDIAN_ACTION_CONFIGURE, NULL,
        POLKIT_CHECK_AUTHORIZATION_FLAGS_ALLOW_USER_INTERACTION, NULL,
        on_authorization, change);
    g_object_unref(subject);
    g_object_unref(authority);
}

static void on_bus_acquired(GDBusConnection *bus, const char *name,
                            gpointer data)
{
    static const GDBusInterfaceVTable functions = {
        .method_call = on_method_call, .get_property = get_property
    };
    struct service *service = data;

    (void)name;
    if (g_dbus_connection_register_object(
            bus, GUARDIAN_BUS_PATH, service->node->interfaces[0], &functions,
            service, NULL, NULL) != 0) {
        service->bus = g_object_ref(bus);
    }
}

/* Without the bus name, nobody can control the service. Stop, so that the
 * problem is visible. */
static void on_name_lost(GDBusConnection *bus, const char *name, gpointer data)
{
    struct service *service = data;

    (void)bus;
    (void)name;
    g_printerr("%s\n", _("Could not connect to D-Bus, or another Guardian "
                         "service is already running."));
    service->failed = true;
    g_main_loop_quit(service->loop);
}

static gboolean on_poll(gpointer data)
{
    struct service *service = data;

    if (guardian_monitor_poll(&service->monitor)) {
        announce_change(service);
    }
    return G_SOURCE_CONTINUE;
}

static int run(bool session_bus, bool dry_run, const char *state_dir)
{
    struct service service = {.session_bus = session_bus};
    struct guardian_settings settings;
    char *state_path = g_build_filename(state_dir, "key.state", NULL);
    int status = EXIT_FAILURE;

    service.settings_path = g_build_filename(state_dir, "settings.conf", NULL);
    service.monitor.state_path = state_path;
    service.monitor.all_sessions = !session_bus;
    service.monitor.dry_run = dry_run;

    if (guardian_settings_load(service.settings_path, &settings)) {
        guardian_monitor_apply(&service.monitor, &settings);
        if (session_bus) {
            g_printerr("%s\n", _("Development mode: changes do not require a "
                                 "password."));
        }
        service.node = g_dbus_node_info_new_for_xml(interface_xml, NULL);
        service.loop = g_main_loop_new(NULL, FALSE);
        const guint owner = g_bus_own_name(
            session_bus ? G_BUS_TYPE_SESSION : G_BUS_TYPE_SYSTEM,
            GUARDIAN_BUS_NAME, G_BUS_NAME_OWNER_FLAGS_DO_NOT_QUEUE,
            on_bus_acquired, NULL, on_name_lost, &service, NULL);
        g_timeout_add(POLL_INTERVAL_MS, on_poll, &service);
        g_main_loop_run(service.loop);
        g_bus_unown_name(owner);
        g_clear_object(&service.bus);
        g_main_loop_unref(service.loop);
        g_dbus_node_info_unref(service.node);
        status = service.failed ? EXIT_FAILURE : EXIT_SUCCESS;
    } else {
        g_printerr("%s\n", _("The settings are damaged or can be accessed by "
                             "others. Stopping."));
    }
    g_free(service.settings_path);
    g_free(state_path);
    return status;
}

int main(int argc, char **argv)
{
    static gboolean session_bus = FALSE;
    static gboolean dry_run = FALSE;
    static gboolean version = FALSE;
    static char *state_dir = NULL;
    static const GOptionEntry options[] = {
        {"session-bus", 0, 0, G_OPTION_ARG_NONE, &session_bus,
         N_("Run as the current user, for development"), NULL},
        {"state-dir", 0, 0, G_OPTION_ARG_FILENAME, &state_dir,
         N_("Directory for settings and key state"), N_("DIRECTORY")},
        {"dry-run", 0, 0, G_OPTION_ARG_NONE, &dry_run,
         N_("Say when the screen would be locked, but do not lock it"), NULL},
        {"version", 0, 0, G_OPTION_ARG_NONE, &version,
         N_("Show the version"), NULL},
        {NULL, 0, 0, G_OPTION_ARG_NONE, NULL, NULL, NULL}
    };
    /* Restrict the process before doing anything else. */
    const bool ready = guardian_process_restrict() && guardian_token_init();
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
    if (!parsed) {
        g_printerr("%s\n", error->message);
        g_error_free(error);
        return EXIT_FAILURE;
    }
    if (argc > 1) {
        g_printerr("%s", _("Unknown arguments. Try --help.\n"));
        return EXIT_FAILURE;
    }
    if (version) {
        g_print("guardiand %s\n", GUARDIAN_VERSION);
        return EXIT_SUCCESS;
    }
    return run(session_bus, dry_run,
               state_dir != NULL ? state_dir : DEFAULT_STATE_DIR);
}
