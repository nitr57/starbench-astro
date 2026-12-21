#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Fetches the source archives of the Qt modules that packaging/qt-sources.sha256 lists from Qt's
# download server and checks them against the SHA-256 sums there; the release workflow
# (.github/workflows/release.yml) attaches them to the release beside the packages, so that the
# source of the Qt libraries in the packages can be had from the same place as the packages.
#
# Usage: packaging/fetch-qt-sources.sh <folder>
#
# The archives of a release are looked for under official_releases/ and, once Qt has moved the
# release, under archive/. STARBENCH_QT_DOWNLOAD replaces https://download.qt.io (for a test with
# a local copy, file:///...).

set -euo pipefail

if [[ $# -ne 1 ]]; then
    echo "usage: $0 <folder>" >&2
    exit 2
fi
here=$(cd "$(dirname "$0")" && pwd)
list=$here/qt-sources.sha256
folder=$1
base=${STARBENCH_QT_DOWNLOAD:-https://download.qt.io}

mkdir -p "$folder"
sums=$(grep -vE '^[[:space:]]*(#|$)' "$list")
[[ -n $sums ]] || { echo "no archives listed in $list" >&2; exit 1; }

while read -r _ name; do
    version=$(sed -n 's/^.*-everywhere-src-\([0-9][0-9.]*[0-9]\)\.tar\.xz$/\1/p' <<<"$name")
    [[ -n $version ]] || { echo "not the name of a Qt source archive: $name" >&2; exit 1; }
    series=${version%.*}
    found=false
    for area in official_releases archive; do
        url=$base/$area/qt/$series/$version/submodules/$name
        if curl --fail --location --silent --show-error --retry 3 --output "$folder/$name" \
            "$url"; then
            found=true
            echo "$name: $url"
            break
        fi
    done
    $found || { echo "$name was found neither under official_releases nor archive" >&2; exit 1; }
done <<<"$sums"

(cd "$folder" && sha256sum --check --strict -) <<<"$sums"
