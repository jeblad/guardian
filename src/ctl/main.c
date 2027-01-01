/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

/* Shows and changes the settings of the Guardian service. It needs no
 * privileges: the service decides whether a change is allowed. */

#include "bus/names.h"

#include <gio/gio.h>
#include <libintl.h>
#include <locale.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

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
    } else if (g_strcmp0(name, GUARDIAN_ERROR_WRONG_PIN) == 0) {
        g_printerr("%s\n", _("The PIN is wrong."));
    } else if (g_strcmp0(name, GUARDIAN_ERROR_LONG_PIN) == 0) {
        g_printerr("%s\n", _("The PIN is as long as a password. Recognize PINs "
                             "by check bits, or register without the PIN."));
    } else if (g_strcmp0(name, GUARDIAN_ERROR_UNKNOWN_LENGTH) == 0) {
        g_printerr("%s\n", _("Set the minimum password length first, or register "
                             "without the PIN."));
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

static void show_keys(GVariant *values, const char *wanted)
{
    GVariantIter *keys = NULL;
    const char *kind = NULL, *id = NULL, *name = NULL, *detail = NULL;
    gint64 last_used = 0;
    gboolean connected = FALSE, pin = FALSE, only = FALSE;

    if (!g_variant_lookup(values, "Keys", GUARDIAN_KEYS_TYPE, &keys)) {
        return;
    }
    while (g_variant_iter_next(keys, "(&s&s&s&sxbbb)", &kind, &id, &name,
                               &detail, &last_used, &connected, &pin, &only)) {
        if (!g_str_equal(kind, wanted)) {
            continue;
        }
        GDateTime *time = g_date_time_new_from_unix_local(last_used);
        char *when = time != NULL ? g_date_time_format(time, "%x %H:%M") : NULL;
        g_print("  %s  %s  %s  %s", id, name, detail,
                connected ? _("Connected") : when != NULL ? when : "");
        if (g_str_equal(kind, GUARDIAN_KIND_SECURITY)) {
            g_print("  %s", pin ? _("Verification")
                                : _("Presence"));
        } else if (only) {
            g_print("  %s", _("Only a key"));
        }
        g_print("\n");
        g_free(when);
        g_clear_pointer(&time, g_date_time_unref);
    }
    g_variant_iter_free(keys);
}

static void show_cameras(GVariant *values)
{
    GVariantIter *cameras = NULL;
    const char *id = NULL, *name = NULL, *detail = NULL;
    gboolean connected = FALSE;

    if (!g_variant_lookup(values, "Cameras", GUARDIAN_CAMERAS_TYPE, &cameras)) {
        return;
    }
    while (g_variant_iter_next(cameras, "(&s&s&sbs)", &id, &name, &detail,
                               &connected, NULL)) {
        g_print("  %s  %s  %s  %s\n", id, name, detail,
                connected ? _("Connected") : _("Not connected"));
    }
    g_variant_iter_free(cameras);
}

static void show_inputs(GVariant *values)
{
    GVariantIter *inputs = NULL;
    const char *id = NULL, *name = NULL, *detail = NULL;
    gboolean connected = FALSE, keyboard = FALSE, mouse = FALSE;

    if (!g_variant_lookup(values, "Inputs", GUARDIAN_INPUTS_TYPE, &inputs)) {
        return;
    }
    while (g_variant_iter_next(inputs, "(&s&s&sbbb)", &id, &name, &detail,
                               &connected, &keyboard, &mouse)) {
        g_print("  %s  %s  %s  %s  %s\n", id, name, detail,
                keyboard && mouse ? _("Keyboard and mouse")
                    : keyboard ? _("Keyboard") : _("Mouse"),
                connected ? _("Connected") : _("Not connected"));
    }
    g_variant_iter_free(inputs);
}

static int show_status(GDBusConnection *bus)
{
    gboolean present = FALSE, armed = FALSE, dry_run = FALSE;
    gboolean enabled = TRUE, switching = FALSE, camera = FALSE;
    guint32 seconds = 0;
    gint64 recovery = 0;
    guint32 password_length = 0, answer = 0;
    guint64 deadline = 0;
    gboolean pin_bits = FALSE, lock_failed = FALSE;
    GVariant *values = get_all(bus);

    if (values == NULL) {
        return EXIT_FAILURE;
    }
    g_variant_lookup(values, "Enabled", "b", &enabled);
    g_variant_lookup(values, "Switching", "b", &switching);
    g_variant_lookup(values, "Camera", "b", &camera);
    g_variant_lookup(values, "KeyPresent", "b", &present);
    g_variant_lookup(values, "Armed", "b", &armed);
    g_variant_lookup(values, "DryRun", "b", &dry_run);
    g_variant_lookup(values, "LockFailed", "b", &lock_failed);
    g_variant_lookup(values, "HardLockSeconds", "u", &seconds);
    g_variant_lookup(values, "AnswerSeconds", "u", &answer);
    g_variant_lookup(values, "Question", GUARDIAN_QUESTION_TYPE, NULL,
                     &deadline);
    g_variant_lookup(values, "PinBits", "b", &pin_bits);
    g_variant_lookup(values, "PasswordLength", "u", &password_length);
    g_variant_lookup(values, "RecoveryCreated", "x", &recovery);

    GVariant *keys =
        g_variant_lookup_value(values, "Keys", G_VARIANT_TYPE_ARRAY);
    const bool registered = keys != NULL && g_variant_n_children(keys) > 0;
    g_clear_pointer(&keys, g_variant_unref);

    if (switching) {
        g_print("%s\n", _("The screen will be locked. The changes take effect "
                          "when you have unlocked it."));
    }
    if (!enabled) {
        g_print("%s\n", _("Guardian is turned off."));
    } else if (!registered) {
        g_print("%s\n", _("No keys are registered."));
    } else if (present) {
        g_print("%s\n", _("A key is connected."));
    } else if (armed) {
        g_print("%s\n", _("The key is gone. The screen is about to be locked."));
    } else {
        g_print("%s\n", _("Waiting for a key. Guardian needs to see a key being "
                          "removed to infer that you are leaving."));
    }
    if (lock_failed) {
        g_print("%s\n", _("The screen could not be locked the last time."));
    }
    if (dry_run) {
        g_print("%s\n", _("This is a dry run. The screen is never locked."));
    }
    g_print("%s\n", camera ? _("The camera may be used. So far, it only shows "
                                    "its picture in the settings.")
                           : _("The camera is turned off."));
    g_print(_("Seconds before hard locking: %u\n"), seconds);
    g_print(_("Soft locking: asks before the screen is dimmed, with %u seconds "
              "to answer\n"), answer);
    if (deadline > 0) {
        g_print("%s\n", _("The user has been asked for a response."));
    }
    if (pin_bits) {
        g_print("%s\n", _("PINs are recognized by check bits."));
    } else if (password_length > 0) {
        g_print(_("PINs are recognized by being shorter than %u characters.\n"),
                password_length);
    } else {
        g_print("%s\n", _("PINs cannot be used until the minimum password "
                          "length is set."));
    }
    g_print("%s\n", recovery > 0 ? _("There is a valid recovery code.")
                                 : _("There is no recovery code."));
    g_print("%s\n", _("Memory keys:"));
    show_keys(values, GUARDIAN_KIND_MEMORY);
    g_print("%s\n", _("Security keys:"));
    show_keys(values, GUARDIAN_KIND_SECURITY);
    g_print("%s\n", _("Cameras that may be used:"));
    show_cameras(values);
    g_print("%s\n", _("Keyboards and mice that may be used. None is used yet:"));
    show_inputs(values);
    g_variant_unref(values);
    return EXIT_SUCCESS;
}

static int show_devices(GDBusConnection *bus)
{
    GVariantIter *devices = NULL;
    const char *kind = NULL, *path = NULL, *label = NULL, *detail = NULL;
    gboolean has_pin = FALSE;
    GVariant *values = get_all(bus);

    if (values == NULL) {
        return EXIT_FAILURE;
    }
    if (g_variant_lookup(values, "Devices", GUARDIAN_DEVICES_TYPE, &devices)) {
        while (g_variant_iter_next(devices, "(&s&s&s&sb)", &kind, &path, &label,
                                   &detail, &has_pin)) {
            g_print("%s  %s  %s  %s%s\n", kind, path, label, detail,
                    has_pin ? "  PIN" : "");
        }
        g_variant_iter_free(devices);
    }
    g_variant_unref(values);
    return EXIT_SUCCESS;
}

static GVariant *setting(const char *name, const char *text)
{
    guint64 number = 0;
    GVariantBuilder changes;

    g_variant_builder_init(&changes, G_VARIANT_TYPE("a{sv}"));
    if (g_str_equal(name, "answer-seconds")
        && g_ascii_string_to_unsigned(text, 10, 0, G_MAXUINT32, &number,
                                      NULL)) {
        g_variant_builder_add(&changes, "{sv}", "AnswerSeconds",
                              g_variant_new_uint32((guint32)number));
    } else if (g_str_equal(name, "password-length")
        && g_ascii_string_to_unsigned(text, 10, 0, G_MAXUINT32, &number,
                                      NULL)) {
        g_variant_builder_add(&changes, "{sv}", "PasswordLength",
                              g_variant_new_uint32((guint32)number));
    } else if (g_str_equal(name, "recognize-pin")
               && (g_str_equal(text, "length") || g_str_equal(text, "bits"))) {
        g_variant_builder_add(&changes, "{sv}", "PinBits",
                              g_variant_new_boolean(g_str_equal(text, "bits")));
    } else if (g_str_equal(name, "hard-lock-seconds")
        && g_ascii_string_to_unsigned(text, 10, 0, G_MAXUINT32, &number,
                                      NULL)) {
        g_variant_builder_add(&changes, "{sv}", "HardLockSeconds",
                              g_variant_new_uint32((guint32)number));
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

/* Reads the PIN without showing it. It is never an argument, since arguments are
 * visible to others and end up in the history of the shell. */
static bool read_pin(char *pin, size_t size)
{
    struct termios shown, hidden;
    const bool terminal = tcgetattr(STDIN_FILENO, &shown) == 0;

    if (terminal) {
        hidden = shown;
        hidden.c_lflag &= ~(tcflag_t)ECHO;
        g_printerr("%s", _("PIN of the security key: "));
        if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &hidden) != 0) {
            return false;
        }
    }
    const bool ok = fgets(pin, (int)size, stdin) != NULL;
    if (terminal) {
        tcsetattr(STDIN_FILENO, TCSAFLUSH, &shown);
        g_printerr("\n");
    }
    pin[strcspn(pin, "\n")] = '\0';
    return ok && pin[0] != '\0' && g_utf8_validate(pin, -1, NULL);
}

static int add_key(GDBusConnection *bus, const char *path, const char *name,
                   bool use_pin)
{
    char pin[128] = "";
    int status = EXIT_FAILURE;

    /* Without a buffer, no copy of the PIN is left behind there. */
    setvbuf(stdin, NULL, _IONBF, 0);
    if (use_pin && !read_pin(pin, sizeof pin)) {
        g_printerr("%s\n", _("No PIN was given."));
    } else {
        if (g_str_has_prefix(path, "/dev/hidraw")) {
            g_printerr("%s\n", _("Touch the security key when it blinks."));
        }
        status = change(bus, "AddKey", g_variant_new("(sss)", path, name, pin));
    }
    explicit_bzero(pin, sizeof pin);
    return status;
}

/* The code is shown only once, and becomes valid when the user has confirmed that
 * it is stored. */
static int renew_recovery_code(GDBusConnection *bus)
{
    char answer[8];
    const char *code = NULL;
    int status = EXIT_FAILURE;
    GVariant *reply = call(bus, GUARDIAN_BUS_INTERFACE, "NewRecoveryCode", NULL,
                           G_VARIANT_TYPE("(s)"));

    if (reply == NULL) {
        return EXIT_FAILURE;
    }
    g_variant_get(reply, "(&s)", &code);
    g_print("%s\n", code);
    g_printerr("%s", _("Store the code in a safe place, and press Return to "
                       "make it valid. "));
    if (fgets(answer, sizeof answer, stdin) != NULL) {
        status = change(bus, "ConfirmRecoveryCode", g_variant_new("(s)", code));
    } else {
        g_printerr("%s\n", _("The new code is not valid."));
    }
    g_variant_unref(reply);
    return status;
}

static bool valid_command(int count, char **words)
{
    for (int i = 0; i < count; i++) {
        if (!g_utf8_validate(words[i], -1, NULL)) {
            return false;
        }
    }
    return (count == 1 && (g_str_equal(words[0], "status")
                           || g_str_equal(words[0], "devices")
                           || g_str_equal(words[0], "ask")
                           || g_str_equal(words[0], "on")
                           || g_str_equal(words[0], "off")
                           || g_str_equal(words[0], "new-recovery-code")))
        || (count == 2 && (g_str_equal(words[0], "remove")
                           || (g_str_equal(words[0], "camera")
                               && (g_str_equal(words[1], "on")
                                   || g_str_equal(words[1], "off")))))
        || (count == 3 && (g_str_equal(words[0], "set")
                           || g_str_equal(words[0], "add")
                           || g_str_equal(words[0], "rename")
                           || (g_str_equal(words[0], "only-key")
                               && (g_str_equal(words[2], "on")
                                   || g_str_equal(words[2], "off")))));
}

static int run(GDBusConnection *bus, char **words, bool use_pin)
{
    if (g_str_equal(words[0], "status")) {
        return show_status(bus);
    }
    if (g_str_equal(words[0], "devices")) {
        return show_devices(bus);
    }
    if (g_str_equal(words[0], "new-recovery-code")) {
        return renew_recovery_code(bus);
    }
    if (g_str_equal(words[0], "ask")) {
        return change(bus, "Ask", g_variant_new("()"));
    }
    if (g_str_equal(words[0], "on") || g_str_equal(words[0], "off")) {
        return change(bus, "SetEnabled",
                      g_variant_new("(b)", g_str_equal(words[0], "on")));
    }
    if (g_str_equal(words[0], "camera")) {
        return change(bus, "SetCamera",
                      g_variant_new("(b)", g_str_equal(words[1], "on")));
    }
    if (g_str_equal(words[0], "set")) {
        return change(bus, "Change", setting(words[1], words[2]));
    }
    if (g_str_equal(words[0], "remove")) {
        return change(bus, "RemoveKey", g_variant_new("(s)", words[1]));
    }
    if (g_str_equal(words[0], "only-key")) {
        return change(bus, "SetKeyOnly",
                      g_variant_new("(sb)", words[1],
                                    g_str_equal(words[2], "on")));
    }
    if (g_str_equal(words[0], "add")) {
        return add_key(bus, words[1], words[2], use_pin);
    }
    return change(bus, "RenameKey", g_variant_new("(ss)", words[1], words[2]));
}

int main(int argc, char **argv)
{
    static gboolean session_bus = FALSE;
    static gboolean use_pin = FALSE;
    static const GOptionEntry options[] = {
        {"session-bus", 0, 0, G_OPTION_ARG_NONE, &session_bus,
         N_("Use a service started with --session-bus"), NULL},
        {"pin", 0, 0, G_OPTION_ARG_NONE, &use_pin,
         N_("Ask for the PIN when adding a security key"), NULL},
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
        "  on|off\n"
        "  camera on|off\n"
        "  devices\n"
        "  add DEVICE NAME\n"
        "  rename ID NAME\n"
        "  only-key ID on|off\n"
        "  remove ID\n"
        "  new-recovery-code\n"
        "  ask\n"
        "  set hard-lock-seconds SECONDS\n"
        "  set answer-seconds SECONDS\n"
        "  set recognize-pin length|bits\n"
        "  set password-length LENGTH");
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
    const int status = run(bus, argv + 1, use_pin);
    g_object_unref(bus);
    return status;
}
