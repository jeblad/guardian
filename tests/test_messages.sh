#!/bin/sh
# SPDX-FileCopyrightText: 2026 John Erling Blad
# SPDX-License-Identifier: GPL-3.0-only
#
# Checks the files with messages: no text is empty, too long or repeated.
set -eu
export LC_ALL=C.UTF-8

for file in "$1"/*.txt; do
    iconv -f UTF-8 -t UTF-8 "$file" >/dev/null
    awk -v file="$file" '
        function check() {
            if (text ~ /^[ \n]*$/) { print file ": empty text"; bad = 1 }
            if (length(text) > 240) { print file ": too long: " text; bad = 1 }
            if (text in seen) { print file ": repeated: " text; bad = 1 }
            seen[text] = 1; text = ""
        }
        $0 == "%" { check(); next }
        { text = text (text == "" ? "" : "\n") $0 }
        END { check(); exit bad }' "$file"
done
