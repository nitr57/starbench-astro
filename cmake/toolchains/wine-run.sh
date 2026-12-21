#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Runs a Windows program under Wine for the tests of a build made with mingw-w64.cmake. The
# arguments before "--" are folders of DLLs the program needs (MinGW's run-time libraries, Qt),
# put on Wine's search path; the rest is the program and its arguments.
#
# Arguments that are absolute Linux paths of existing folders or files in existing folders are
# passed as Windows paths (Z:\...): a Windows program would otherwise read "/home/..." as an
# option, as Catch2 does.

windows_path() {
    printf 'Z:%s' "$(printf '%s' "$1" | tr '/' '\\')"
}

path=""
while [ "$#" -gt 0 ] && [ "$1" != "--" ]; do
    path="${path:+$path;}$(windows_path "$1")"
    shift
done
[ "$#" -gt 0 ] && shift

arguments=()
for argument in "$@"; do
    if [[ "$argument" == /?* && -d "$(dirname -- "$argument")" ]]; then
        arguments+=("$(windows_path "$argument")")
    else
        arguments+=("$argument")
    fi
done

# Wine does not pass the variables QT_* on to Windows programs, which would take the Linux values
# for their own; it passes WINEQT_* as QT_* instead. Without this a Qt program would not see
# QT_QPA_PLATFORM=offscreen and would open its windows on the display.
for name in $(compgen -e | grep '^QT_'); do
    wine_name="WINE$name"
    if [ -z "${!wine_name+set}" ]; then
        export "$wine_name=${!name}"
    fi
done

export WINEPATH="${path}${WINEPATH:+;$WINEPATH}"
export WINEDEBUG="${WINEDEBUG:--all}"
exec wine "${arguments[@]}"
