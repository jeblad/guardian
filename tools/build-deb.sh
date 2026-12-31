#!/bin/sh
# SPDX-FileCopyrightText: 2026 John Erling Blad
# SPDX-License-Identifier: GPL-3.0-only

# Builds the Debian packages in build/deb. The source is copied first, since
# dpkg-buildpackage writes the packages to the directory above the source.
set -eu
cd "$(dirname "$0")/.."
output=build/deb
rm -rf "$output"
mkdir -p "$output/source"
git ls-files -z --cached --others --exclude-standard -- ':!*.png' |
    tar --create --null --files-from=- |
    tar --extract --directory="$output/source"
cd "$output/source"
dpkg-buildpackage --build=binary --no-sign
