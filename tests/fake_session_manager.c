/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

/* Stands in for the session manager of GNOME on a private bus. Number 1 only
 * stops logging out, and number 2 keeps the screen awake. */

#include <gio/gio.h>

#define NAME "org.gnome.SessionManager"
#define PATH "/org/gnome/SessionManager"

static const char xml[] =
    "<node><interface name='" NAME "'>"
    "<method name='GetInhibitors'><arg type='ao' direction='out'/></method>"
    "</interface><interface name='" NAME ".Inhibitor'>"
    "<method name='GetAppId'><arg type='s' direction='out'/></method>"
    "<method name='GetReason'><arg type='s' direction='out'/></method>"
    "<method name='GetFlags'><arg type='u' direction='out'/></method>"
    "</interface></node>";

static void on_call(GDBusConnection *bus, const char *sender, const char *path,
                    const char *interface, const char *method,
                    GVariant *arguments, GDBusMethodInvocation *call,
                    gpointer data)
{
    const gboolean awake = g_str_has_suffix(path, "2");
    GVariant *reply = NULL;

    (void)bus;
    (void)sender;
    (void)interface;
    (void)arguments;
    (void)data;
    if (g_str_equal(method, "GetInhibitors")) {
        reply = g_variant_new_parsed("([objectpath '" PATH "/Inhibitor1', '"
                                     PATH "/Inhibitor2'],)");
    } else if (g_str_equal(method, "GetFlags")) {
        reply = g_variant_new("(u)", awake ? 8U : 1U);
    } else if (g_str_equal(method, "GetAppId")) {
        reply = g_variant_new("(s)", awake ? "Player <b>" : "Editor");
    } else {
        reply = g_variant_new("(s)", "Playing nothing much");
    }
    g_dbus_method_invocation_return_value(call, reply);
}

int main(void)
{
    static const GDBusInterfaceVTable vtable = {.method_call = on_call};
    GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
    GDBusNodeInfo *node = g_dbus_node_info_new_for_xml(xml, NULL);

    if (bus == NULL || node == NULL) {
        return 1;
    }
    g_dbus_connection_register_object(bus, PATH, node->interfaces[0], &vtable,
                                      NULL, NULL, NULL);
    g_dbus_connection_register_object(bus, PATH "/Inhibitor1",
                                      node->interfaces[1], &vtable, NULL, NULL,
                                      NULL);
    g_dbus_connection_register_object(bus, PATH "/Inhibitor2",
                                      node->interfaces[1], &vtable, NULL, NULL,
                                      NULL);
    g_bus_own_name_on_connection(bus, NAME, G_BUS_NAME_OWNER_FLAGS_NONE, NULL,
                                 NULL, NULL, NULL);
    g_main_loop_run(g_main_loop_new(NULL, FALSE));
    return 0;
}
