/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

/* Locks the session when the key has been removed.
 *
 * It only ever locks the screen. It runs as the user, so anyone with access to
 * the open session can stop it. */

#include "core/key_watch.h"
#include "core/process.h"
#include "token/token.h"

#include <gio/gio.h>
#include <libintl.h>
#include <locale.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <time.h>
#include <unistd.h>

#define _(text) gettext(text)
#define N_(text) (text)

#define POLL_INTERVAL_MS 500U
#define CALL_TIMEOUT_MS 2000
#define DEFAULT_GRACE_SECONDS 7
#define MAX_GRACE_SECONDS 60

enum screen { SCREEN_UNKNOWN = 0, SCREEN_OPEN, SCREEN_LOCKED };

struct session {
    const char *token_path;
    const char *state_path;
    struct guardian_key_watch watch;
    dev_t device;
    bool key_present;
    bool lock_wanted;
    bool dry_run;
};

/* Includes time spent suspended. */
static uint64_t now_ms(void)
{
    struct timespec now;

    if (clock_gettime(CLOCK_BOOTTIME, &now) != 0) {
        return 0;
    }
    return (uint64_t)now.tv_sec * 1000U + (uint64_t)now.tv_nsec / 1000000U;
}

/* After a stick has been pulled out, the kernel may still answer from its cache
 * until the file system is unmounted. The device itself is gone from sysfs at
 * once. File systems without a device of their own have major number 0. */
static bool device_exists(dev_t device)
{
    char path[64];

    if (major(device) == 0) {
        return true;
    }
    g_snprintf(path, sizeof path, "/sys/dev/block/%u:%u", major(device),
               minor(device));
    return access(path, F_OK) == 0;
}

/* A key that stays in place is verified only when it appears. */
static bool key_is_present(struct session *session)
{
    struct stat info;

    if (lstat(session->token_path, &info) != 0 || !device_exists(info.st_dev)) {
        return false;
    }
    if (session->key_present && info.st_dev == session->device) {
        return true;
    }
    session->device = info.st_dev;
    return guardian_token_verify(session->token_path, session->state_path)
        == GUARDIAN_TOKEN_ACCEPTED;
}

static enum screen screen_state(void)
{
    enum screen screen = SCREEN_UNKNOWN;
    GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);

    if (bus != NULL) {
        GVariant *reply = g_dbus_connection_call_sync(
            bus, "org.gnome.ScreenSaver", "/org/gnome/ScreenSaver",
            "org.gnome.ScreenSaver", "GetActive", NULL, G_VARIANT_TYPE("(b)"),
            G_DBUS_CALL_FLAGS_NONE, CALL_TIMEOUT_MS, NULL, NULL);
        if (reply != NULL) {
            gboolean active = FALSE;
            g_variant_get(reply, "(b)", &active);
            screen = active ? SCREEN_LOCKED : SCREEN_OPEN;
            g_variant_unref(reply);
        }
        g_object_unref(bus);
    }
    return screen;
}

static bool request_lock(void)
{
    GError *error = NULL;
    GVariant *reply = NULL;
    GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, &error);

    if (bus != NULL) {
        reply = g_dbus_connection_call_sync(
            bus, "org.freedesktop.login1",
            "/org/freedesktop/login1/session/auto",
            "org.freedesktop.login1.Session", "Lock", NULL, NULL,
            G_DBUS_CALL_FLAGS_NONE, CALL_TIMEOUT_MS, NULL, &error);
        g_object_unref(bus);
    }
    if (reply == NULL) {
        g_printerr(_("Could not lock the screen: %s\n"),
                   error != NULL ? error->message : "?");
        g_clear_error(&error);
        return false;
    }
    g_variant_unref(reply);
    return true;
}

/* Keeps trying until the desktop confirms that the screen is locked. If the
 * desktop cannot tell, an accepted request has to be enough. */
static void lock_screen(struct session *session)
{
    if (session->dry_run) {
        g_print("%s\n", _("The screen would have been locked now."));
        session->lock_wanted = false;
        return;
    }
    const enum screen screen = screen_state();
    if (screen == SCREEN_LOCKED) {
        g_print("%s\n", _("The screen is locked."));
        session->lock_wanted = false;
    } else if (request_lock() && screen == SCREEN_UNKNOWN) {
        session->lock_wanted = false;
    }
}

static gboolean poll_key(gpointer data)
{
    struct session *session = data;
    const bool present = key_is_present(session);

    if (present != session->key_present) {
        g_print("%s\n", present ? _("The key is present.")
                                : _("The key is gone."));
        session->key_present = present;
    }
    if (guardian_key_watch_update(&session->watch, present, now_ms())) {
        session->lock_wanted = true;
    }
    if (session->lock_wanted) {
        lock_screen(session);
    }
    return G_SOURCE_CONTINUE;
}

int main(int argc, char **argv)
{
    static gboolean dry_run = FALSE;
    static gint grace = DEFAULT_GRACE_SECONDS;
    static const GOptionEntry options[] = {
        {"dry-run", 0, 0, G_OPTION_ARG_NONE, &dry_run,
         N_("Say when the screen would be locked, but do not lock it"), NULL},
        {"grace", 0, 0, G_OPTION_ARG_INT, &grace,
         N_("Seconds from the key is removed until the screen is locked"),
         N_("SECONDS")},
        {NULL, 0, 0, G_OPTION_ARG_NONE, NULL, NULL, NULL}
    };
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

    GOptionContext *context = g_option_context_new(_("KEY-FILE STATE-FILE"));
    g_option_context_add_main_entries(context, options, GUARDIAN_TEXT_DOMAIN);
    const bool parsed = g_option_context_parse(context, &argc, &argv, &error);
    g_option_context_free(context);
    if (!parsed) {
        g_printerr("%s\n", error->message);
        g_error_free(error);
        return EXIT_FAILURE;
    }
    if (argc != 3 || grace < 0 || grace > MAX_GRACE_SECONDS) {
        g_printerr("%s", _("Unknown arguments. Try --help.\n"));
        return EXIT_FAILURE;
    }

    struct session session = {
        .token_path = argv[1], .state_path = argv[2], .dry_run = dry_run
    };
    guardian_key_watch_init(&session.watch, (uint64_t)grace * 1000U);
    if (screen_state() == SCREEN_UNKNOWN) {
        g_printerr("%s", _("Warning: cannot check whether the screen is "
                           "locked.\n"));
    }
    poll_key(&session);
    if (!session.key_present) {
        g_print("%s\n", _("Waiting for the key. The screen is not locked until "
                          "the key has been present."));
    }

    GMainLoop *loop = g_main_loop_new(NULL, FALSE);
    g_timeout_add(POLL_INTERVAL_MS, poll_key, &session);
    g_main_loop_run(loop);
    g_main_loop_unref(loop);
    return EXIT_SUCCESS;
}
