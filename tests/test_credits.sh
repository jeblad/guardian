#!/bin/sh
# SPDX-FileCopyrightText: 2026 John Erling Blad
# SPDX-License-Identifier: GPL-3.0-only
#
# Nobody who has contributed may be left out of the credits. The history tells
# who they are, so the test is skipped where there is none.
set -eu
cd "$1"
skipped=77
git rev-parse --is-inside-work-tree >/dev/null 2>&1 || exit "$skipped"
[ "$(git rev-parse --is-shallow-repository)" = false ] || exit "$skipped"
dir=$(mktemp -d "$2/credits-test-XXXXXX")
trap 'rm -r "$dir"' EXIT
failed=0

# The author of every commit must be in AUTHORS. Use .mailmap if somebody has
# changed their name. Accounts of services end with [bot].
git log --format=%aN >"$dir/all"
if [ -e wiki/.git ]; then git -C wiki log --format=%aN >>"$dir/all"; fi
grep -v '\[bot\]$' "$dir/all" | sort -u >"$dir/names" || :
while IFS= read -r name; do
    grep -qxF -- "$name" AUTHORS || {
        echo "missing in AUTHORS: $name" >&2
        failed=1
    }
done <"$dir/names"

# A name that has been in translator-credits, one per line, must stay there.
credits() {
    msgattrib --no-wrap --no-obsolete 2>/dev/null | sed -n '
        /^msgid "translator-credits"$/,/^$/ {
            s/^msgstr "\(.*\)"$/\1/p
            s/^"\(.*\)"$/\1/p
        }' | sed 's/\\n/\n/g' | sed 's/ *<[^>]*>//; s/^ *//; s/ *$//; /^$/d'
}
for po in po/*.po; do
    credits <"$po" >"$dir/now"
    for commit in $(git log --format=%H -- "$po"); do
        git show "$commit:$po" 2>/dev/null | credits
    done | sort -u >"$dir/before"
    while IFS= read -r name; do
        grep -qxF -- "$name" "$dir/now" || {
            echo "missing in translator-credits in $po: $name" >&2
            failed=1
        }
    done <"$dir/before"
done
exit "$failed"
