/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

/* Stands in for the idle monitor of GNOME on a private bus. It prints the time of
 * each watch, and then tells twice a second that the user has been inactive. */

#include <gio/gio.h>

#define NAME "org.gnome.Mutter.IdleMonitor"
#define PATH "/org/gnome/Mutter/IdleMonitor/Core"

static const char xml[] =
    "<node><interface name='" NAME "'>"
    "<method name='AddIdleWatch'><arg type='t' direction='in'/>"
    "<arg type='u' direction='out'/></method>"
    "<method name='RemoveWatch'><arg type='u' direction='in'/></method>"
    "</interface></node>";

static guint32 last, watch;

static void on_call(GDBusConnection *bus, const char *sender, const char *path,
                    const char *interface, const char *method,
                    GVariant *arguments, GDBusMethodInvocation *call,
                    gpointer data)
{
    guint64 interval = 0;
    GVariant *reply = NULL;

    (void)bus;
    (void)sender;
    (void)path;
    (void)interface;
    (void)data;
    if (g_str_equal(method, "AddIdleWatch")) {
        g_variant_get(arguments, "(t)", &interval);
        watch = ++last;
        g_print("watch %" G_GUINT64_FORMAT "\n", interval);
        reply = g_variant_new("(u)", watch);
    } else {
        watch = 0;
    }
    g_dbus_method_invocation_return_value(call, reply);
}

static gboolean on_time(gpointer bus)
{
    if (watch != 0) {
        g_dbus_connection_emit_signal(bus, NULL, PATH, NAME, "WatchFired",
                                      g_variant_new("(u)", watch), NULL);
    }
    return G_SOURCE_CONTINUE;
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
    g_bus_own_name_on_connection(bus, NAME, G_BUS_NAME_OWNER_FLAGS_NONE, NULL,
                                 NULL, NULL, NULL);
    g_timeout_add(500, on_time, bus);
    g_main_loop_run(g_main_loop_new(NULL, FALSE));
    return 0;
}
