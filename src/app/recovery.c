/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#include "app/recovery.h"

#include "app/help.h"
#include "bus/names.h"

#include <libintl.h>
#include <string.h>

#define _(text) gettext(text)

/* Long enough for the user to enter a password. */
#define TIMEOUT_MS 120000

static void show_message(struct guardian_recovery_row *recovery,
                         const char *text)
{
    adw_toast_overlay_add_toast(recovery->toasts, adw_toast_new(text));
}

static char *describe(const struct guardian_recovery_row *recovery)
{
    if (recovery->created == 0) {
        return g_strdup(_("There is no recovery code."));
    }
    GDateTime *time = g_date_time_new_from_unix_local(recovery->created);
    char *when = time != NULL ? g_date_time_format(time, "%x %H:%M") : NULL;
    char *text = g_strdup_printf(_("Valid. Created %s"),
                                 when != NULL ? when : "?");
    g_free(when);
    g_clear_pointer(&time, g_date_time_unref);
    return text;
}

static void show_state(struct guardian_recovery_row *recovery)
{
    char *text = describe(recovery);

    adw_action_row_set_subtitle(recovery->row, text);
    gtk_button_set_label(recovery->button, recovery->created == 0
                                               ? _("Create…") : _("Replace…"));
    gtk_widget_set_sensitive(GTK_WIDGET(recovery->row),
                             recovery->service != NULL && !recovery->busy);
    g_free(text);
}

/* Calls the service. The row is inactive until on_done has been called. */
static void call_service(struct guardian_recovery_row *recovery,
                         const char *method, GVariant *arguments,
                         GAsyncReadyCallback on_done)
{
    recovery->busy = true;
    show_state(recovery);
    g_dbus_proxy_call(recovery->service, method, arguments,
                      G_DBUS_CALL_FLAGS_NO_AUTO_START, TIMEOUT_MS, NULL,
                      on_done, recovery);
}

static void on_confirmed(GObject *source, GAsyncResult *result, gpointer data)
{
    struct guardian_recovery_row *recovery = data;
    GVariant *reply =
        g_dbus_proxy_call_finish(G_DBUS_PROXY(source), result, NULL);

    recovery->busy = false;
    show_message(recovery,
                 reply != NULL ? _("The new recovery code is valid.")
                               : _("The new code is not valid. Make another "
                                   "one."));
    g_clear_pointer(&reply, g_variant_unref);
    show_state(recovery);
}

static void on_copy(struct guardian_recovery_row *recovery)
{
    gdk_clipboard_set_text(gtk_widget_get_clipboard(GTK_WIDGET(recovery->row)),
                           recovery->code);
}

/* The user has closed the dialog. The old code is valid until the user says that
 * the new one is stored. */
static void on_answer(struct guardian_recovery_row *recovery,
                      const char *answer)
{
    GdkClipboard *clipboard =
        gtk_widget_get_clipboard(GTK_WIDGET(recovery->row));

    if (recovery->code == NULL) {
        return; /* Already answered. */
    }
    if (g_str_equal(answer, "stored") && recovery->service != NULL) {
        call_service(recovery, "ConfirmRecoveryCode",
                     g_variant_new("(s)", recovery->code), on_confirmed);
    }
    /* Only if nothing else has been copied since. */
    if (gdk_clipboard_is_local(clipboard)) {
        gdk_clipboard_set_content(clipboard, NULL);
    }
    explicit_bzero(recovery->code, strlen(recovery->code));
    g_clear_pointer(&recovery->code, g_free);
}

static void show_code(struct guardian_recovery_row *recovery)
{
    AdwDialog *dialog = adw_alert_dialog_new(
        _("New Recovery Code"),
        _("Write down the code, and keep it away from this computer. If you copy "
          "it, paste it before you close this. It is only shown now. If you "
          "cancel, nothing is changed."));
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *code = gtk_label_new(recovery->code);
    GtkWidget *copy = gtk_button_new_from_icon_name("edit-copy-symbolic");

    gtk_widget_add_css_class(code, "monospace");
    gtk_widget_add_css_class(copy, "flat");
    gtk_widget_set_tooltip_text(copy, _("Copy the code"));
    g_signal_connect_swapped(copy, "clicked", G_CALLBACK(on_copy), recovery);
    gtk_widget_set_halign(box, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(box), code);
    gtk_box_append(GTK_BOX(box), copy);
    adw_alert_dialog_set_extra_child(ADW_ALERT_DIALOG(dialog), box);
    adw_alert_dialog_add_responses(ADW_ALERT_DIALOG(dialog),
                                   "cancel", _("Cancel"),
                                   "stored", _("I Have Stored It"), NULL);
    adw_alert_dialog_set_response_appearance(
        ADW_ALERT_DIALOG(dialog), "stored", ADW_RESPONSE_SUGGESTED);
    adw_alert_dialog_set_close_response(ADW_ALERT_DIALOG(dialog), "cancel");
    g_signal_connect_swapped(dialog, "response", G_CALLBACK(on_answer),
                             recovery);
    adw_dialog_present(dialog, GTK_WIDGET(recovery->row));
}

static void on_renewed(GObject *source, GAsyncResult *result, gpointer data)
{
    struct guardian_recovery_row *recovery = data;
    GError *error = NULL;
    GVariant *reply =
        g_dbus_proxy_call_finish(G_DBUS_PROXY(source), result, &error);

    recovery->busy = false;
    if (reply != NULL && g_variant_is_of_type(reply, G_VARIANT_TYPE("(s)"))) {
        g_variant_get(reply, "(s)", &recovery->code);
        show_code(recovery);
    } else {
        char *name = error != NULL ? g_dbus_error_get_remote_error(error) : NULL;
        show_message(recovery,
                     g_strcmp0(name, GUARDIAN_ERROR_NOT_AUTHORIZED) == 0
                         ? _("The change was not authorized.")
                         : _("Could not make a new recovery code."));
        g_free(name);
    }
    g_clear_error(&error);
    g_clear_pointer(&reply, g_variant_unref);
    show_state(recovery);
}

static void on_renew(struct guardian_recovery_row *recovery)
{
    call_service(recovery, "NewRecoveryCode", NULL, on_renewed);
}

GtkWidget *guardian_recovery_build(struct guardian_recovery_row *recovery,
                                   AdwToastOverlay *toasts)
{
    GtkWidget *group = adw_preferences_group_new();
    GtkWidget *button = gtk_button_new();

    recovery->toasts = toasts;
    recovery->row = ADW_ACTION_ROW(adw_action_row_new());
    recovery->button = GTK_BUTTON(button);
    adw_preferences_group_set_title(ADW_PREFERENCES_GROUP(group),
                                    _("Recovery code"));
    adw_preferences_group_set_description(
        ADW_PREFERENCES_GROUP(group),
        _("For when your keys are lost. It cannot be used yet, since Guardian "
          "does not handle the login"));
    guardian_help_add_link(ADW_PREFERENCES_GROUP(group), "Recovery-Code");
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(recovery->row),
                                  _("Recovery code"));
    gtk_widget_set_valign(button, GTK_ALIGN_CENTER);
    g_signal_connect_swapped(button, "clicked", G_CALLBACK(on_renew), recovery);
    adw_action_row_add_suffix(recovery->row, button);
    adw_preferences_group_add(ADW_PREFERENCES_GROUP(group),
                              GTK_WIDGET(recovery->row));
    show_state(recovery);
    return group;
}

void guardian_recovery_update(struct guardian_recovery_row *recovery,
                              GDBusProxy *service, gint64 created)
{
    recovery->service = service;
    recovery->created = created;
    show_state(recovery);
}
