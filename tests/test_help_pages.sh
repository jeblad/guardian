#!/bin/sh
# SPDX-FileCopyrightText: 2026 John Erling Blad
# SPDX-License-Identifier: GPL-3.0-only

# Tests the program that turns the wiki into the help.
set -u
tool=$1
directory=$(mktemp -d)
trap 'rm -rf "$directory"' EXIT
failed=0

fail() {
    echo "FAILED: $1"
    failed=1
}

# Starts over with a wiki that has one term and the given front page.
prepare() {
    rm -rf "$directory/wiki" "$directory/help" "$directory/sums.c"
    mkdir "$directory/wiki"
    printf '%s\n' "$1" > "$directory/wiki/Home.md"
    printf '<!-- a note -->\n<!-- term: key -->\n### Key\n\n1 < 2 & more.\n' \
        > "$directory/wiki/Glossary.md"
    echo 'Not a page' > "$directory/wiki/_Sidebar.md"
}

run() {
    "$tool" "$directory/wiki" "$directory/help" en "$directory/sums.c" "$@" \
        2> "$directory/errors"
}

# The front page must become exactly this line.
converts() {
    prepare "$1"
    run || fail "refused: $1"
    printf "$2\n" > "$directory/expected"
    cmp -s "$directory/expected" "$directory/help/en/Home.help" \
        || fail "wrong result for: $1: $(cat "$directory/help/en/Home.help")"
}

refuses() {
    prepare "$1"
    if run; then
        fail "accepted: $1"
    fi
    [ ! -e "$directory/sums.c" ] || fail "wrote checksums for: $1"
}

converts 'Some **bold** and *soft* `a<b`' \
    'p\t0\t0\tSome <b>bold</b> and <i>soft</i> <tt>a&lt;b</tt>'
converts '## Title' 'h2\t0\t0\tTitle'
converts '  - Nested & more' 'li\t2\t0\tNested &amp; more'
converts '3. Third' 'ol\t1\t3\tThird'
converts '5 * 3 [x] \*' 'p\t0\t0\t5 * 3 [x] *'
converts '[[the front|Home]]' 'p\t0\t0\t<a href="page:Home">the front</a>'
converts '[[k|Glossary#key]]' \
    'p\t0\t0\t<a href="term:key" title="1 &amp;lt; 2 &amp;amp; more.">k</a>'
converts '[web](https://example.org/?a=1&b=2)' \
    'p\t0\t0\t<a href="https://example.org/?a=1&amp;b=2" title="https://example.org/?a=1&amp;amp;b=2">web</a>'
converts '```
a  **b**
c
```' 'code\t0\t0\ta  **b**&#10;c'
converts 'One
paragraph <!-- hidden -->' 'p\t0\t0\tOne paragraph'

refuses '[[Missing]]'
refuses '[[k|Glossary#missing]]'
refuses '[file](file:///etc/passwd)'
refuses '[script](javascript:alert(1))'
refuses '<b>HTML</b>'
refuses '![image](images/x.png)'
refuses '| a | b |'
refuses '**no end'
refuses '**wrong *order** here*'
refuses '```
no end'

prepare 'Text'
run Home Glossary || fail 'refused pages that exist'
grep -q '"en/Home.help"' "$directory/sums.c" || fail 'no checksum for the page'
if grep -q Sidebar "$directory/sums.c"; then
    fail 'the sidebar became a page'
fi
sum=$(sha256sum "$directory/help/en/Home.help" | cut -d ' ' -f 1)
grep -q "$sum" "$directory/sums.c" || fail 'wrong checksum'
if run Missing; then
    fail 'accepted a required page that does not exist'
fi
exit "$failed"
