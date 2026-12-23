#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Smoke test of a package made by CPack (cmake/StarbenchPackaging.cmake), as a user would get it:
# unpacks it into an empty directory and runs the programs from there with an environment that
# names nothing outside it (no Qt, no library or plugin paths), so that only what the package
# holds can be found. It checks that
#   - starbench --version and starbench-cli --version print the version,
#   - starbench-cli processes runs the engine,
#   - starbench --self-test starts the graphical program on Qt's offscreen platform, with the
#     plugins of the package, and finds Qt's German translation there if the package has one,
#   - on Linux, no Qt or ICU library resolves outside the package: ldd of the programs, and the
#     libraries the dynamic loader really loaded during the self-test (LD_DEBUG),
#   - a separate copy starts with a replaced Qt Core on each system. Linux release builds
#     supply STARBENCH_TEST_CORE from build-qt-core.sh. Other tests change only metadata.
#
# Usage: packaging/smoke-test.sh <package file> <directory to unpack into> <expected version>
# The package is .tar.gz or .AppImage (Linux), .zip (Windows) or .dmg (macOS).
# Runs in bash on all three systems (Git Bash on Windows).

set -euo pipefail

if [[ $# -ne 3 ]]; then
    echo "usage: $0 <package file> <directory to unpack into> <expected version>" >&2
    exit 2
fi
package=$(cd "$(dirname "$1")" && pwd)/$(basename "$1")
work=$2
version=$3
version_regex=${version//./\\.}

fail() {
    echo "smoke test FAILED: $*" >&2
    exit 1
}

if [[ -e "$work" ]] && [[ -n "$(ls -A "$work")" ]]; then
    fail "$work is not empty"
fi
mkdir -p "$work"
work=$(cd "$work" && pwd -P)
mkdir -p "$work/home" "$work/tmp"

echo "== Unpacking $(basename "$package") ($(du -h "$package" | cut -f1)) into $work"
case "$package" in
    *.AppImage)
        # GitHub runners need no FUSE device. Test the launcher too, not just its payload.
        (cd "$work" && "$package" --appimage-extract >/dev/null)
        mv "$work/squashfs-root" "$work/$(basename "$package" .AppImage)"
        ;;
    *.tar.gz | *.zip)
        (cd "$work" && cmake -E tar xf "$package")
        ;;
    *.dmg)
        mount_point=$(mktemp -d)
        hdiutil attach -nobrowse -readonly -mountpoint "$mount_point" "$package" >/dev/null
        cp -R "$mount_point"/. "$work"/
        hdiutil detach "$mount_point" >/dev/null
        ;;
    *)
        fail "unknown kind of package: $package"
        ;;
esac
echo "   $(find "$work" -type f | wc -l | tr -d ' ') files, $(du -sh "$work" | cut -f1) unpacked;" \
    "at the top: $(ls "$work" | grep -vxE 'home|tmp' | tr '\n' ' ')"

case "$(uname -s)" in
    Linux)
        system=linux
        root=$(cd "$work"/starbench-*/ && pwd -P)
        gui=$root/bin/starbench
        cli=$root/bin/starbench-cli
        ;;
    Darwin)
        system=macos
        root=$work
        gui=$root/Starbench.app/Contents/MacOS/Starbench
        cli=$root/Starbench.app/Contents/MacOS/starbench-cli
        codesign --verify --deep --strict --verbose=2 "$root/Starbench.app"
        ;;
    MINGW* | MSYS* | CYGWIN*)
        system=windows
        root=$(cd "$work"/starbench-*/ && pwd -P)
        gui=$root/starbench.exe
        cli=$root/starbench-cli.exe
        ;;
    *)
        fail "unknown system $(uname -s)"
        ;;
esac
[[ -x "$gui" ]] || fail "$gui is missing"
[[ -x "$cli" ]] || fail "$cli is missing"

# The environment of the programs: only what a program needs to run at all, and Qt's offscreen
# platform. Settings, caches and data go into the unpacked directory.
environment=(
    "HOME=$work/home"
    "TMPDIR=$work/tmp"
    "XDG_CONFIG_HOME=$work/home/config"
    "XDG_CACHE_HOME=$work/home/cache"
    "XDG_DATA_HOME=$work/home/data"
    "XDG_RUNTIME_DIR=$work/tmp"
    "QT_QPA_PLATFORM=offscreen"
)
qt_path=$root
if [[ $system == windows ]]; then
    # Windows programs need these to start; the system folders hold no Qt.
    system_root=${SYSTEMROOT:-${SystemRoot:-C:\\Windows}}
    environment+=(
        "SYSTEMROOT=$system_root"
        "WINDIR=$system_root"
        "TEMP=$(cygpath -w "$work/tmp")"
        "TMP=$(cygpath -w "$work/tmp")"
        "PATH=$(cygpath -u "$system_root")/System32:$(cygpath -u "$system_root")"
    )
    # Qt reports paths with forward slashes and a drive letter.
    qt_path=$(cygpath -m "$root")
else
    environment+=("PATH=/usr/bin:/bin")
fi
chmod 700 "$work/tmp"

run() {
    env -i "${environment[@]}" "$@"
}

if [[ $package == *.AppImage ]]; then
    (cd "$root/runtime-sources" && sha256sum --strict -c sources.sha256)
    test -s "$root/licenses/appimage/LGPL-2.1.txt" || fail "missing libfuse licence"
    test -x "$root/AppRun" && test -f "$root/.DirIcon" || fail "incomplete AppDir"
    desktop-file-validate "$root"/*.desktop
    [[ $(run "$package" --appimage-extract-and-run --version) == "starbench $version" ]] ||
        fail "AppImage GUI launch failed"
    [[ $(run "$package" --appimage-extract-and-run --cli --version) == "starbench-cli $version" ]] ||
        fail "AppImage CLI launch failed"
fi

echo "== starbench --version"
output=$(run "$gui" --version | tr -d '\r')
echo "$output"
[[ $output =~ ^starbench\ $version_regex$ ]] || fail "starbench --version printed '$output'"

echo "== starbench-cli --version"
output=$(run "$cli" --version | tr -d '\r')
echo "$output"
[[ $output =~ ^starbench-cli\ $version_regex$ ]] ||
    fail "starbench-cli --version printed '$output'"

echo "== starbench-cli processes"
run "$cli" processes >"$work/processes.txt" || fail "starbench-cli processes failed"
head -n 3 "$work/processes.txt"

echo "== starbench --self-test"
debug=(QT_DEBUG_PLUGINS=1)
if [[ $system == linux ]]; then
    debug+=(LD_DEBUG=files LD_DEBUG_OUTPUT="$work/loader")
fi
status=0
env -i "${environment[@]}" "${debug[@]}" "$gui" --self-test >"$work/self-test.out" \
    2>"$work/self-test.err" || status=$?
cat "$work/self-test.out"
echo "-- Qt's plugin loading (QT_DEBUG_PLUGINS):"
grep -E "checking directory path|loaded library|Got keys" "$work/self-test.err" | head -n 40 || true
if [[ $status -ne 0 ]]; then
    cat "$work/self-test.err" >&2
    fail "starbench --self-test exited with $status"
fi
output=$(tr -d '\r' <"$work/self-test.out")
[[ $output =~ ^starbench:\ self-test\ passed:\ Qt\ [0-9.]+,\ platform\ \'offscreen\' ]] ||
    fail "starbench --self-test printed '$output'"
[[ $output == *"plugins from $qt_path/"* ]] ||
    fail "the plugins did not come from the package ($qt_path)"
german=$(find "$root" -name qtbase_de.qm)
if [[ -n $german ]]; then
    [[ $output == *"Qt's German translation: $qt_path/"*"qtbase_de.qm"* ]] ||
        fail "the program does not find Qt's German translation of the package (${german#"$root"/})"
fi
outside=$(grep -E "checking directory path" "$work/self-test.err" | grep -vF "$qt_path" || true)
[[ -z $outside ]] || fail "Qt looked for plugins outside the package: $outside"

if [[ $system == linux ]]; then
    echo "== Libraries the dynamic loader loaded during the self-test"
    loaded=$(grep -h "calling init:" "$work"/loader.* | sed -e 's/.*calling init: //' | sort -u)
    echo "$loaded" | grep -E "/lib(Qt6|icu)" || fail "no Qt library was loaded"
    foreign=$(echo "$loaded" | grep -E "/lib(Qt6|icu)" | grep -vF "$root/" || true)
    [[ -z $foreign ]] || fail "Qt or ICU libraries were loaded from outside the package: $foreign"
    echo "-- and the system libraries it took from the machine:"
    echo "$loaded" | grep -vF "$root/" | sed -e 's/^/   /'

    echo "== ldd of the programs and the platform plugins"
    # Qt's own binaries carry the run path $ORIGIN, so a plugin examined on its own finds the Qt
    # libraries next to it. A distribution's Qt has none: there only the run path of the program
    # leads to them, which ldd of a plugin alone does not see, and the plugins are not checked.
    files=("$gui" "$cli")
    if readelf -d "$root/lib/libQt6Core.so.6" | grep -q RUNPATH; then
        files+=("$root"/plugins/platforms/*.so)
    else
        echo "   (the Qt libraries have no run path of their own; plugins not examined alone)"
    fi
    for file in "${files[@]}"; do
        listing=$(run ldd "$file")
        missing=$(echo "$listing" | grep "not found" || true)
        [[ -z $missing ]] || echo "   ${file#"$root"/}: not found on this machine: $missing"
        foreign=$(echo "$listing" | grep -E "lib(Qt6|icu)[^ ]* => " | grep -vF "=> $root/" || true)
        [[ -z $foreign ]] ||
            fail "${file#"$root"/} resolves Qt or ICU outside the package: $foreign"
        echo "   ${file#"$root"/}: $(echo "$listing" | grep -cE "lib(Qt6|icu)[^ ]* => $root/") Qt" \
            "and ICU libraries, all inside the package"
    done
    echo "== Highest symbol versions the package needs from the system"
    for file in "$gui" "$cli" "$root"/lib/*.so.*; do
        [[ -L $file ]] && continue
        objdump -T "$file" 2>/dev/null | grep -oE "(GLIBC|GLIBCXX)_[0-9.]+" || true
    done | sort -u -t_ -k1,1 -k2,2V |
        awk -F_ '{last[$1] = $0} END {for (k in last) print "   " last[k]}'

    echo "== Starting a separate copy with a replacement Qt Core"
    swap=$work/replacement
    cp -a "$root" "$swap"
    core=$swap/lib/libQt6Core.so.6
    if [[ -n ${STARBENCH_TEST_CORE:-} ]]; then
        cp "$STARBENCH_TEST_CORE" "$work/replacement.so"
    else
        objcopy --add-section .starbench-test="$work/self-test.out" "$core" "$work/replacement.so"
    fi
    mv -f "$work/replacement.so" "$core"
    cmp -s "$root/lib/libQt6Core.so.6" "$core" && fail "Qt Core was not replaced"
    launcher=$swap/bin/starbench
    if [[ $package == *.AppImage ]]; then
        launcher=$swap/AppRun
    fi
    run LD_DEBUG=libs "$launcher" --self-test \
        >"$work/replacement.out" 2>"$work/replacement.err"
    grep -F "starbench: self-test passed:" "$work/replacement.out"
    grep -F "calling init: $swap/" "$work/replacement.err" | grep -F "/libQt6Core.so.6" ||
        fail "the loader did not initialise the replacement Qt Core"
    sha256sum "$root/lib/libQt6Core.so.6" "$core"
elif [[ $system == windows ]]; then
    echo "== Starting a separate Windows copy with a replacement Qt Core"
    swap=$work/replacement
    cp -R "$root" "$swap"
    core=$swap/Qt6Core.dll
    # Change only the test copy, outside the loaded PE sections.
    [[ -f "$core" ]] || fail "Qt6Core.dll missing"
    printf 'Starbench package test\n' >> "$core"
    cmp -s "$root/Qt6Core.dll" "$core" && fail "Qt Core was not replaced"
    output=$(run "$swap/starbench.exe" --self-test | tr -d '\r')
    [[ $output == "starbench: self-test passed:"*"plugins from $(cygpath -m "$swap")/"* ]] ||
        fail "the replacement did not load its own plugins: $output"
    sha256sum "$root/Qt6Core.dll" "$core"
else
    echo "== Re-signing a separate macOS copy with a replacement Qt Core"
    # The entire unpacked DMG is inventoried. Keep the extra bundle outside it.
    swap=$(mktemp -d "$work/../qt-swap.XXXXXXXX")
    swap=$(cd "$swap" && pwd -P)
    app=$swap/Starbench.app
    ditto "$root/Starbench.app" "$app"
    framework=Contents/Frameworks/QtCore.framework
    codesign --force --sign - --timestamp=none --identifier org.starbench.test.core \
        "$app/$framework"
    codesign --force --sign - --timestamp=none "$app"
    codesign --verify --deep --strict --verbose=2 "$app"
    cmp -s "$root/Starbench.app/$framework/QtCore" "$app/$framework/QtCore" &&
        fail "Qt Core was not replaced"
    run DYLD_PRINT_LIBRARIES=1 "$app/Contents/MacOS/Starbench" --self-test \
        >"$work/replacement.out" 2>"$work/replacement.err"
    grep -F "starbench: self-test passed:" "$work/replacement.out"
    grep -F "$app/$framework/" "$work/replacement.err" | grep -F '/QtCore'
fi

echo "== Smoke test passed: $(basename "$package")"
