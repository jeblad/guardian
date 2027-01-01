/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_APP_HELP_H
#define GUARDIAN_APP_HELP_H

#include <adwaita.h>

#define GUARDIAN_WEBSITE "https://github.com/jeblad/guardian"

/* The help is the wiki of the project, installed beside the program; see
 * src/tool/help_pages.c. Its pages are shown in the same window as the
 * settings, and the user goes back and forward between them. */

/* The view that shows the settings and the help. */
AdwNavigationView *guardian_help_view_new(void);
/* A header bar for a page in the view, with buttons for going back and forward. */
GtkWidget *guardian_help_header_new(void);

/* Opens a page in the view that widget is in. If the page is
 * missing or has been changed, it is opened in the browser. */
void guardian_help_open(GtkWidget *widget, const char *page);
/* A text that ends with "Read more". The label must be made by the first one. */
GtkWidget *guardian_help_label_new(void);
void guardian_help_label_set(GtkWidget *label, const char *text,
                             const char *page);
/* Adds "Read more" to the description of the group. */
void guardian_help_add_link(AdwPreferencesGroup *group, const char *page);

#endif
