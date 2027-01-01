#!/bin/sh
# SPDX-FileCopyrightText: 2026 John Erling Blad
# SPDX-License-Identifier: GPL-3.0-only

# Builds the Debian packages in build/deb. The source is copied first, since
# dpkg-buildpackage writes the packages to the directory above the source.
set -eu
cd "$(dirname "$0")/.."
if [ ! -e wiki/Home.md ]; then
    echo "The help is missing. Run: git submodule update --init" >&2
    exit 1
fi
output=build/deb
rm -rf "$output"
mkdir -p "$output/source"
git ls-files -z --cached --others --exclude-standard -- ':!*.png' |
    tar --create --exclude=.git --null --files-from=- |
    tar --extract --directory="$output/source"
cd "$output/source"
dpkg-buildpackage --build=binary --no-sign
