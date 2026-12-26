#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Writes THIRD-PARTY-CODE-IN-QT.txt in this folder: the notices and licence texts of the code of
third parties in the Qt libraries and plugins that Starbench's packages carry, for one Qt
release.

The data are Qt's own: the attribution files (qt_attribution.json) of the modules qtbase, qtsvg
and qtwayland at the release's tag, the licence files they name and, where an entry names none,
Qt's copy of the licence in the module's LICENSES folder. Everything is read file by file from
Qt's mirror of its repositories on GitHub (the list of files through GitHub's interface, the
files from raw.githubusercontent.com); nothing else is downloaded and nothing is run.

COMPONENTS below says, for each folder of attribution files, where in Qt the code is and in
which packages: the Qt libraries and plugins each package holds are those
cmake/StarbenchDeployQt.cmake deploys. Where Qt's binaries of a system may use the system's copy
of a library instead (FreeType, HarfBuzz, libpng, libjpeg, PCRE2, zlib, double-conversion), or
Qt does not say on which systems the code is used, the component is listed for every package:
rather one too many than one too few. EXCLUDED names the attribution files of code that no
package holds, with the reason. A Qt release with an attribution file that is in neither list
stops the script, so that a new component is not left out unnoticed.

Usage: packaging/licenses/qt/generate.py <Qt version> [--cache <folder>]
       (from anywhere; writes THIRD-PARTY-CODE-IN-QT.txt beside this script; --cache keeps the
       downloaded files in <folder> and reads them from there the next time)

After a change of the Qt version in .github/workflows/package.yml: run this with the new
version, read the difference of the file, and update packaging/qt-sources.sha256 (see
docs/licensing.md, "Releases").
"""

import html
import json
import os
import re
import sys
import urllib.request

MODULES = ("qtbase", "qtsvg", "qtwayland")
ALL = ("Linux", "Windows", "macOS")
LINUX = ("Linux",)
WINDOWS = ("Windows",)
MACOS = ("macOS",)

# Folder of an attribution file -> (where in Qt the code is, the packages that hold it).
COMPONENTS = {
    "qtbase/src/corelib/text": ("Qt Core", ALL),
    "qtbase/src/corelib/global": ("Qt Core", ALL),
    "qtbase/src/corelib/kernel": ("Qt Core", MACOS),
    "qtbase/src/corelib/mimetypes/3rdparty": ("Qt Core", ALL),
    "qtbase/src/3rdparty/blake2": ("Qt Core", ALL),
    "qtbase/src/3rdparty/double-conversion": ("Qt Core", ALL),
    "qtbase/src/3rdparty/easing": ("Qt Core", ALL),
    "qtbase/src/3rdparty/forkfd": ("Qt Core", ("Linux", "macOS")),
    "qtbase/src/3rdparty/md4": ("Qt Core", ALL),
    "qtbase/src/3rdparty/md5": ("Qt Core", ALL),
    "qtbase/src/3rdparty/pcre2": ("Qt Core", ALL),
    "qtbase/src/3rdparty/rfc6234": ("Qt Core", ALL),
    "qtbase/src/3rdparty/sha1": ("Qt Core", ALL),
    "qtbase/src/3rdparty/sha3": ("Qt Core", ALL),
    "qtbase/src/3rdparty/siphash": ("Qt Core", ALL),
    "qtbase/src/3rdparty/tinycbor": ("Qt Core", ALL),
    "qtbase/src/3rdparty/zlib": ("Qt Core, Qt GUI and Qt Network", ALL),
    "qtbase/src/3rdparty/freetype": ("Qt GUI and the platform plugins", ALL),
    "qtbase/src/3rdparty/harfbuzz-ng": ("Qt GUI", ALL),
    "qtbase/src/3rdparty/libpng": ("Qt GUI", ALL),
    "qtbase/src/3rdparty/md4c": ("Qt GUI", ALL),
    "qtbase/src/3rdparty/emoji-segmenter": ("Qt GUI", ALL),
    "qtbase/src/3rdparty/icc": ("Qt GUI", ALL),
    "qtbase/src/3rdparty/pixman": ("Qt GUI (on ARM processors)", ALL),
    "qtbase/src/3rdparty/VulkanMemoryAllocator": ("Qt GUI", ALL),
    "qtbase/src/3rdparty/D3D12MemoryAllocator": ("Qt GUI", WINDOWS),
    "qtbase/src/gui/rhi": ("Qt GUI", WINDOWS),
    "qtbase/src/gui/opengl": ("Qt GUI", ("Linux", "Windows")),
    "qtbase/src/gui/painting": ("Qt GUI", ALL),
    "qtbase/src/gui/text": ("Qt GUI", ALL),
    "qtbase/src/gui/vulkan": ("Qt GUI", ALL),
    "qtbase/util/gradientgen": ("Qt GUI", ALL),
    "qtbase/src/3rdparty/libjpeg": ("the JPEG image format plugin (qjpeg)", ALL),
    "qtbase/src/3rdparty/libpsl": ("Qt Network", ALL),
    "qtbase/src/dbus": ("Qt D-Bus", LINUX),
    "qtbase/src/3rdparty/wintab": ("the platform plugin for Windows (qwindows)", WINDOWS),
    "qtbase/src/3rdparty/xcb": ("the X11 platform plugin (Qt XCB QPA)", LINUX),
    "qtbase/src/plugins/platforms/cocoa": ("the platform plugin for macOS (qcocoa)", MACOS),
    "qtbase/src/3rdparty/wayland/protocols/":
        ("Qt Wayland Client and the Wayland plugins", LINUX),
    "qtsvg/src/svg": ("Qt SVG", ALL),
    "qtwayland/src/3rdparty/protocol/ivi": ("the Wayland shell integration plugins", LINUX),
}

# Attribution files of code that no package holds.
EXCLUDED = {
    "qtbase/cmake/3rdparty/": "CMake files of Qt's build, not part of its binaries",
    "qtbase/src/3rdparty/android/": "Android only",
    "qtbase/src/3rdparty/gradle/": "Android only",
    "qtbase/src/3rdparty/wasm/": "WebAssembly only",
    "qtbase/src/3rdparty/sqlite/": "the SQLite plugin of Qt SQL, which no package holds",
    "qtbase/src/testinternal/": "Qt's own tests",
    "qtbase/src/testlib/": "Qt Test, which no package holds",
}

HERE = os.path.dirname(os.path.abspath(__file__))
OUTPUT = os.path.join(HERE, "THIRD-PARTY-CODE-IN-QT.txt")
RULE = "-" * 89


class Source:
    """The files of the Qt modules at one tag, read through a local cache."""

    def __init__(self, version, cache):
        self.tag = "v" + version
        self.cache = cache
        self.trees = {}

    def _read(self, url, local):
        if self.cache:
            path = os.path.join(self.cache, local)
            if os.path.exists(path):
                with open(path, "rb") as file:
                    return file.read()
        request = urllib.request.Request(url, headers={"User-Agent": "starbench-licence-file"})
        with urllib.request.urlopen(request, timeout=60) as response:
            data = response.read()
        if self.cache:
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, "wb") as file:
                file.write(data)
        return data

    def tree(self, module):
        if module not in self.trees:
            url = (f"https://api.github.com/repos/qt/{module}/" + "git" +
                   f"/trees/{self.tag}?recursive=1")
            data = json.loads(self._read(url, f"tree-{module}-{self.tag}.json"))
            if data.get("truncated"):
                sys.exit(f"the list of files of {module} {self.tag} is incomplete")
            self.trees[module] = {entry["path"] for entry in data["tree"]}
        return self.trees[module]

    def file(self, module, path):
        if path not in self.tree(module):
            sys.exit(f"{module} {self.tag} has no file {path}")
        url = f"https://raw.githubusercontent.com/qt/{module}/{self.tag}/{path}"
        return self._read(url, os.path.join(self.tag, module, path))


def text_of(data):
    text = data.decode("utf-8").replace("\r\n", "\n")
    return text.rstrip("\n") + "\n"


def as_list(value):
    if value is None:
        return []
    return value if isinstance(value, list) else [value]


def classify(name):
    """The COMPONENTS entry of an attribution file, None if excluded."""
    folder = os.path.dirname(name)
    for prefix, reason in EXCLUDED.items():
        if name.startswith(prefix):
            return None
    if folder in COMPONENTS:
        return COMPONENTS[folder]
    for prefix, value in COMPONENTS.items():
        if prefix.endswith("/") and name.startswith(prefix):
            return value
    sys.exit(f"{name} is neither in COMPONENTS nor in EXCLUDED of {__file__}: decide whether "
             "the packages hold its code and add it to one of them")


def editable_source(entry):
    """Where the editable form of a component is that Qt's sources hold only as generated code: the
    Public Suffix List, at the revision Qt made psl_data.cpp from. Its licence, MPL-2.0, asks for
    that form."""
    if entry.get("Id") != "psl-data":
        return ""
    match = re.match(r"pkg:generic/psl-data@([0-9a-f]{40})\?", entry.get("PURL", ""))
    if not match:
        sys.exit("the attribution of the Public Suffix List names no revision")
    return ("https://github.com/publicsuffix/list, file public_suffix_list.dat at the revision "
            f"{match.group(1)}. Qt's sources hold only the code generated from it, "
            "psl_data.cpp.")


def wrap(prefix, text, width=89):
    """Lines of at most width characters, the first starting with prefix, the others indented
    as far."""
    indent = " " * len(prefix)
    lines = []
    current = prefix
    empty = True
    for word in text.split():
        if empty:
            current += word
            empty = False
        elif len(current) + 1 + len(word) > width:
            lines.append(current.rstrip())
            current = indent + word
        else:
            current += " " + word
    lines.append(current.rstrip())
    return lines


def main():
    args = sys.argv[1:]
    cache = None
    if "--cache" in args:
        at = args.index("--cache")
        cache = os.path.abspath(args[at + 1])
        del args[at:at + 2]
    if len(args) != 1:
        sys.exit(__doc__)
    version = args[0]
    source = Source(version, cache)

    components = []
    for module in MODULES:
        for path in sorted(source.tree(module)):
            if not path.endswith("/qt_attribution.json"):
                continue
            name = f"{module}/{path}"
            where = classify(name)
            if where is None:
                continue
            entries = json.loads(source.file(module, path), strict=False)
            if isinstance(entries, dict):
                entries = [entries]
            folder = os.path.dirname(path)
            for entry in entries:
                files = as_list(entry.get("LicenseFiles")) or as_list(entry.get("LicenseFile"))
                texts = []
                for licence_file in files:
                    file_path = os.path.normpath(os.path.join(folder, licence_file))
                    texts.append((f"{module}/{file_path}",
                                  text_of(source.file(module, file_path))))
                if not files:
                    ids = entry["LicenseId"].replace("(", " ").replace(")", " ").split()
                    for licence_id in ids:
                        if licence_id in ("OR", "AND", "WITH"):
                            continue
                        file_path = f"LICENSES/{licence_id}.txt"
                        texts.append((f"{module}/{file_path}",
                                      text_of(source.file(module, file_path))))
                copyright_lines = []
                for value in as_list(entry.get("Copyright")):
                    for line in html.unescape(value).splitlines():
                        if line.strip():
                            copyright_lines.append(line.strip())
                components.append({
                    "name": entry["Name"],
                    "version": entry.get("Version", "").strip(),
                    "licence": entry["LicenseId"],
                    "copyright": copyright_lines,
                    "usage": " ".join(entry.get("QtUsage", "").split()),
                    "homepage": entry.get("Homepage", ""),
                    "source": editable_source(entry),
                    "where": where[0],
                    "packages": where[1],
                    "attribution": name,
                    "texts": texts,
                })

    components.sort(key=lambda c: (c["name"].lower(), c["attribution"]))
    # Licence texts that several components share are written once, at the end.
    shared = {}
    for component in components:
        for title, text in component["texts"]:
            shared.setdefault(text, []).append(title)
    numbered = {}
    for text, titles in shared.items():
        if len(titles) > 1:
            numbered[text] = len(numbered) + 1

    out = []
    out.append(f"Code of third parties in Qt {version}, in the Qt libraries and plugins of "
               "Starbench's packages")
    out.append("")
    out.append(f"Qt version: {version}")
    out.append("")
    intro = (
        "A package of Starbench carries Qt's libraries and plugins from Qt's own binary "
        "release (THIRD-PARTY-NOTICES.txt names the Qt modules of the package, says where "
        "their source is and what packaging changes in the files). Qt contains code of third "
        "parties under their own licences. "
        "This file names each such component of the Qt libraries and plugins that a package "
        "can hold, with its version, where in Qt it is, in which packages, its licence, the "
        "copyright Qt records for it and its licence text, as Qt's attribution files "
        f"(qt_attribution.json) of Qt {version} give them. The texts are the files those "
        "name or, where they name none, Qt's copy of the licence in its LICENSES folder; "
        "texts that several components share follow once at the end.")
    out.extend(wrap("", intro))
    out.append("")
    hedge = (
        "Where Qt's binaries for a system may use the system's copy of a library instead of "
        "the one Qt bundles (FreeType, HarfBuzz, libpng, libjpeg, PCRE2, zlib, "
        "double-conversion), or Qt does not say on which systems code is used, the component "
        "is listed for every package. The packages for Windows that are published are built "
        "with MSVC; a package made with MinGW holds Qt Core, Qt GUI, Qt Widgets and Qt "
        "Network without Qt SVG.")
    out.extend(wrap("", hedge))
    out.append("")
    out.extend(wrap("", (
        "Written by packaging/licenses/qt/generate.py of Starbench from "
        + ", ".join(MODULES) + f" at the tag v{version} "
        "(https://code.qt.io/cgit/qt/, mirrored at https://github.com/qt/).")))
    out.append("")
    out.append(f"{len(components)} components:")
    for component in components:
        version_text = f" {component['version']}" if component["version"] else ""
        out.extend(wrap("  ", f"{component['name']}{version_text} ({component['licence']})"))
    out.append("")
    for component in components:
        out.append(RULE)
        version_text = f" {component['version']}" if component["version"] else ""
        out.extend(wrap("", f"{component['name']}{version_text}"))
        out.extend(wrap("  In:        ", component["where"]))
        out.extend(wrap("  Packages:  ", ", ".join(component["packages"])))
        out.extend(wrap("  Licence:   ", component["licence"]))
        if component["usage"]:
            out.extend(wrap("  Qt's note: ", component["usage"]))
        if component["homepage"]:
            out.extend(wrap("  Home:      ", component["homepage"]))
        if component["source"]:
            out.extend(wrap("  Source:    ", component["source"]))
        out.extend(wrap("  Qt's file: ", component["attribution"]))
        if component["copyright"]:
            out.append("  Copyright:")
            for line in component["copyright"]:
                out.append(f"    {line}")
        for title, text in component["texts"]:
            if text in numbered:
                out.extend(wrap("  Text:      ",
                                f"[{numbered[text]}] at the end of this file ({title})"))
        out.append("")
        for title, text in component["texts"]:
            if text in numbered:
                continue
            out.append(f"=== {title}")
            out.append("")
            out.append(text.rstrip("\n"))
            out.append("")
    out.append(RULE)
    out.append("Licence texts that several components share")
    out.append(RULE)
    out.append("")
    for text, number in numbered.items():
        titles = sorted(set(shared[text]))
        out.append(f"=== [{number}] " + titles[0])
        for title in titles[1:]:
            out.append(f"    and {title}")
        out.append("")
        out.append(text.rstrip("\n"))
        out.append("")

    with open(OUTPUT, "w", encoding="utf-8", newline="\n") as file:
        file.write("\n".join(out).rstrip("\n") + "\n")
    print(f"{OUTPUT}: {len(components)} components")


if __name__ == "__main__":
    main()
