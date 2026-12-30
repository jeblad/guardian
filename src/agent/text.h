/* SPDX-FileCopyrightText: 2026 John Erling Blad
 * SPDX-License-Identifier: GPL-3.0-only */

#ifndef GUARDIAN_AGENT_TEXT_H
#define GUARDIAN_AGENT_TEXT_H

#include <glib.h>

#define GUARDIAN_PART_TEXT "text"
#define GUARDIAN_PART_SOURCE "source"

/* Divides a text in the format of fortune into parts, each with its kind and its
 * text, as a floating "a(ss)".
 *
 * A source is marked with "--" and indented, and comes after what it is the
 * source of. There may be several. The last one need not be indented.
 *
 * If the text begins with a dash, and more lines begin with a dash at the same
 * indentation, it is a dialog. These lines are then replies, and not sources.
 *
 * Sources and replies get the given dash. */
GVariant *guardian_text_parse(const char *text, const char *dash);

#endif
