# SPDX-License-Identifier: GPL-3.0-or-later
"""Check bundled data, corresponding sources and the contents of unpacked release packages."""

import argparse
from collections import deque
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import struct
import subprocess
import tarfile
import tempfile
import unicodedata


ROOT = Path(__file__).resolve().parents[1]
LICENCES = ROOT / "packaging/licenses"
ASSETS = ROOT / "packaging/data-licences.json"
GPU = {"glslang", "volk", "vulkan-headers"}
LIBRARIES = {"libxisf", "libtiff", "libraw", "libpng", "libjpeg-turbo", "zlib", "zstd"}
ICU = re.compile(r"lib/libicu(?:uc|data|i18n)\.so\.73(?:\.2)?")
XISF_CREDIT = "Copyright (C) 2026 Dušan Poizl"
KHRONOS = ("Copyright 2014-2026 The Khronos Group Inc.",
           "Copyright 2015-2026 The Khronos Group Inc.")
PACKAGES = {"linux": "linux-x86_64.tar.gz", "appimage": "linux-x86_64.AppImage",
            "windows": "windows-x86_64.zip",
            "macos": "macos-arm64.dmg"}
PRIVATE = {".claude", ".codex", ".env", ".git", ".ssh", "design-proposals",
           "CMakeCache.txt", "CMakeUserPresets.json", "licence-acceptances.json"}
QT_PYTHON = (b".pyenv/versions/3.12.11/bin/ ", b".local/bin ")
HOME = re.compile(rb"(?i)(?:/home/|/Users/|[A-Z]:[\\/]Users[\\/])([\w.-]+)[\\/]")


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def contents(path):
    data = path.read_bytes()
    return data if path.suffix == ".ttf" else data.replace(b"\r\n", b"\n")


def digest(paths):
    group = hashlib.sha256()
    for path in sorted(paths):
        group.update(path.encode() + b"\0" + hashlib.sha256(contents(ROOT / path)).digest())
    return group.hexdigest()


def check_basic_curves(files):
    allowed = {"osc_filters/Full_spectrum_LPF.json", "osc_filters/No_filter.json",
               "osc_filters/UV-IR-Block.json", "osc_sensors/Sony_IMX477.json",
               "wb_refs/Std_illum_D50.json", "wb_refs/Std_illum_D65.json",
               "wb_refs/Std_illum_E.json", "spcc-database-schema.json"}
    prefix = "data/curves/siril-spcc-database/"
    for path in files:
        if path.lower().startswith("data/curves/"):
            own = path in {"data/curves/starbench/Sony_IMX455_mono.json",
                           "data/curves/starbench/cameras.tsv"}
            note = path.startswith((prefix, "data/curves/starbench/")) and (
                PurePosixPath(path).name in {"README.md", "LICENSE.md", "UPSTREAM-README.md"})
            require(note or own or
                    (path.startswith(prefix) and path[len(prefix):] in allowed),
                    f"Do not bundle optional SPCC data: {path}")


def data_inventory(public):
    groups = json.loads(ASSETS.read_text(encoding="utf-8"))["groups"]
    expected = {p.relative_to(ROOT).as_posix() for folder in ("data", "app/fonts")
                for p in (ROOT / folder).rglob("*") if p.is_file()}
    expected.discard("app/fonts/LICENSE.txt")
    expected.update({"engine/src/annotation/glyph_table.cpp", "engine/src/spectra/star_colour.cpp",
                     "engine/src/spectra/measured_spectra_data.cpp",
                     "engine/src/spectra/temperature_table.cpp",
                     "engine/include/starbench/star_colour.h", "tests/star_colour_test.cpp"})
    listed = [path for group in groups.values() for path in group["files"]]
    require(len(listed) == len(set(listed)), "Data files listed twice")
    require(expected == set(listed), f"Update data inventory: {expected ^ set(listed)}")
    pending = []
    check_basic_curves(expected)
    require(hashlib.sha256(contents(LICENCES / "CC-BY-NC-SA-4.0.txt")).hexdigest() ==
            "e66c269d4819aaab34b49ef5220c4ddab6756f21bb5180761a4eb8561f2b7bbd",
            "Unexpected CC BY-NC-SA 4.0 licence text")
    for name, group in groups.items():
        require(group["origin"].strip() and group["files"], f"No provenance for {name}")
        require(group["licence"] in {
            "NOASSERTION", "GPL-3.0-only", "GPL-3.0-or-later",
            "CC-BY-4.0", "CC-BY-SA-4.0", "OFL-1.1"},
                f"Unreviewed licence for {name}")
        # A collection licence alone cannot settle restrictions on its source material.
        if "blocker" in group:
            reason = group["blocker"].strip()
            require(reason, f"Empty distribution blocker for {name}")
            pending.append(f"{name} ({reason})")
        elif group["licence"] == "NOASSERTION":
            pending.append(name)
        actual = digest(group["files"])
        require(actual == group["sha256"], f"Review changes in {name}, current SHA-256 {actual}")
    print(f"Checked {len(listed)} files in {len(groups)} groups.")
    if pending:
        message = "Redistribution unresolved: " + ", ".join(pending)
        require(not public, message)
        print(message)


# Only inspect files proposed for distribution. A digest identifies the retired sequence
# without shipping any of its rows. Accept the old C++ rows and two-column text exports.
RETIRED_SEQUENCE = "2d726e97c3c7da870fa53f5a9c8ba824242d2650733af6aca7a71b1a87af9684"
NUMBER = rb"([+-]?\d+(?:\.\d+)?(?:[eE][+-]?\d+)?)"
PAIR = re.compile(rb"(?m)^[ \t]*\{?[ \t]*" + NUMBER + rb"(?:[ \t]*[,;][ \t]*|[ \t]+)" +
                  NUMBER + rb"[ \t]*\}?,?[ \t]*(?://[^\n]*|#[^\n]*)?\r?$")
SECRET = re.compile(
    rb"-----BEGIN (?:[A-Z0-9]+ )*PRIVATE KEY-----|"
    rb"\b(?:gh[pousr]_[A-Za-z0-9]{36,}|github_pat_[A-Za-z0-9_]{40,}|AKIA[A-Z0-9]{16})\b|"
    rb"https?://[^/\s:@]+:[^/\s@]+@")
PRIVATE_NAMES = {part.lower() for part in PRIVATE} | {
    ".netrc", "_netrc", ".npmrc", ".pypirc", ".git-credentials", "id_rsa", "id_dsa",
    "id_ecdsa", "id_ed25519", ".aws", ".gnupg", ".envrc", ".idea", ".vscode"}


def check_external_data(name, data):
    # No nested archives in the public tree or the installed files. A renamed download
    # should not bypass the checks for plain tables and individual profiles.
    require(not data.startswith((b"PK\x03\x04", b"\x1f\x8b\x08", b"\xfd7zXZ\0", b"BZh",
                                 b"7z\xbc\xaf\x27\x1c", b"\x28\xb5\x2f\xfd"))
            and data[257:262] != b"ustar", f"Review nested archive: {name}")
    if b"\0" in data[:512]:
        return
    if b"wavelength" in data and data.lstrip(b"\xef\xbb\xbf \r\n\t")[:1] in (b"[", b"{"):
        try:
            profile = json.loads(data)
        except (ValueError, RecursionError):
            profile = None
        rows = profile if isinstance(profile, list) else [profile]
        if any(isinstance(row, dict) and "wavelength" in row and
               row.get("type") in ("OSC_SENSOR", "MONO_SENSOR", "OSC_FILTER", "MONO_FILTER",
                                   "OSC_LPF", "WB_REF") for row in rows):
            for prefix in ("data/", "share/starbench/", "Starbench.app/Contents/Resources/"):
                if name.startswith(prefix + "curves/"):
                    require(name.endswith(".json"), f"Disguised SPCC profile: {name}")
                    check_basic_curves(["data/" + name[len(prefix):]])
                    break
            else:
                raise ValueError(f"Uninventoried SPCC profile: {name}")
    heading = rb"(?m)^(?:\xef\xbb\xbf)?[ \t]*#SpT[ \t]+Teff[ \t]+[^\r\n]*\bBp-Rp\b"
    if b"Teff" in data and re.search(heading, data):
        raise ValueError(f"Do not distribute a local stellar sequence: {name}")


def check_retired_data(name, data):
    require(not re.fullmatch(r"(?:eem_dwarf_ubvijhk_colors_teff\.txt|bp-rp\.csv)(?:[.~].*)?",
                             PurePosixPath(name).name.lower()),
            f"Do not distribute local temperature data: {name}")
    if b"\0" in data or data.count(b"\n") < 59:
        return
    rows = deque(maxlen=60)
    for pair in PAIR.finditer(data):
        rows.append(struct.pack("<dd", float(pair[1]), float(pair[2])))
        if len(rows) == rows.maxlen:
            require(hashlib.sha256(b"".join(rows)).hexdigest() != RETIRED_SEQUENCE,
                    f"Retired temperature data: {name}")


def privacy(name, data, *, qt_binary=False):
    path = PurePosixPath(name.replace("\\", "/").lower())
    require(not path.is_absolute() and ".." not in path.parts and
            not re.match(r"^[a-z]:", str(path)) and not PRIVATE_NAMES.intersection(path.parts)
            and not any(p.startswith(".env.") for p in path.parts)
            and path.suffix not in {".pem", ".key", ".pfx", ".p12", ".log", ".ssh", ".ppk"},
            f"Unexpected private file: {name}")
    for match in SECRET.finditer(data):
        # Qt Network and its TLS plugins store standalone PEM delimiters as C strings.
        # Only allow the delimiter with an immediate NUL in a verified Qt binary.
        require(qt_binary and match[0].startswith(b"-----BEGIN ") and
                data[match.end():match.end() + 1] == b"\0", f"Possible credential in {name}")
    check_external_data(name.replace("\\", "/"), data)
    check_retired_data(str(path), data)
    # Public runner accounts and two invented paths in path-redaction tests.
    allowed = {b"runner", b"runneradmin"}
    if name == "app/tests/program_log_test.cpp":
        allowed.update({b"ann", b"anna"})
    if name == "tests/external_licence_test.cpp":
        allowed.add(b"Starbench")
    qt_document = path.suffix == ".spdx" and path.parts[-3:-1] == ("licenses", "qt")
    for match in HOME.finditer(data):
        # The SDK embeds Qt's own build directory in Widgets and its SPDX documents.
        if qt_binary or qt_document:
            if match[1] == b"qt" and data.startswith((b"work/", b"work\\"), match.end()):
                continue
        # The macOS document of qtbase also names the Python that Qt's build used.
        if (qt_document and match[0].startswith(b"/Users/") and match[1] == b"qt" and
                data.startswith(QT_PYTHON, match.end())):
            continue
        require(match[1] in allowed, f"Possible personal development path in {name}")


def git(*args):
    return subprocess.check_output(["git", "--no-optional-locks", "--no-replace-objects", *args],
                                   cwd=ROOT)


def check_files(expected=None):
    if expected is None:
        files = git("ls-files", "-z", "--cached", "--others", "--exclude-standard")
        paths = {p.decode() for p in files.split(b"\0") if p}
    else:
        paths = set(expected)
    checked = {}
    for name in sorted(paths):
        path = ROOT / name
        require(not path.is_symlink() and path.resolve().is_relative_to(ROOT),
                f"Review link: {name}")
        if expected is None and not path.exists():
            continue  # Local preview includes pending deletions.
        data = path.read_bytes()
        checked[name] = blob_id(data)
        if expected is not None:
            require(checked[name] == expected[name], f"File differs from commit: {name}")
        privacy(name, data)
    print(f"Checked {len(checked)} project files.")
    return checked


def preview_public_tree():
    # Keep the working tree, index and object database untouched, including pending deletions.
    files = check_files()
    require(files, "Empty publication preview")
    portable = {unicodedata.normalize("NFC", path).casefold() for path in files}
    require(len(portable) == len(files), "Case or Unicode collision in the publication preview")
    with tempfile.TemporaryDirectory() as scratch:
        archive = Path(scratch) / "preview.tar.gz"
        with tarfile.open(archive, "w:gz", compresslevel=1) as package:
            for name in files:
                package.add(ROOT / name, arcname=name, recursive=False)
        check_project(archive, files)
    require(check_files() == files, "The publication preview changed while it was checked")
    print("Working files match the temporary source archive. Check the final Git export again.")


def check_public_start(tree):
    # Run locally, in the new repository before the first push. Inspect raw commit metadata
    # even in a shallow checkout. Never print personal addresses or credentials.
    require(re.fullmatch(r"[a-f0-9]{40}", tree), "Expected a full reviewed Git tree ID")
    require(git("symbolic-ref", "HEAD").strip() == b"refs/heads/develop" and
            git("for-each-ref", "--format=%(refname)").splitlines() == [b"refs/heads/develop"],
            "Expected only the new develop branch")
    require(git("rev-parse", "--is-shallow-repository").strip() == b"false",
            "Review a complete repository")
    header, message = git("cat-file", "commit", "HEAD").split(b"\n\n", 1)
    lines = header.splitlines()
    require(lines[0] == b"tree " + tree.encode() and not any(
        line.startswith(b"parent ") for line in lines), "Expected the reviewed root tree")
    identities = []
    for role in (b"author", b"committer"):
        records = [line for line in lines if line.startswith(role + b" ")]
        require(len(records) == 1, "Missing or duplicate Git identity")
        match = re.fullmatch(role + rb" nitr57 <((?:\d+\+)?nitr57@users\.noreply\.github\.com)> "
                             rb"\d+ [+-]\d{4}", records[0])
        require(match, "Review the public Git name and noreply address")
        identities.append(match[1])
    require(identities[0] == identities[1], "Different author and committer addresses")
    require(message.strip() == b"Initial public release of Starbench Astro",
            "Review the initial commit message")
    require(not git("status", "--porcelain", "--untracked-files=all"),
            "The public checkout must be clean")
    remotes = git("remote").splitlines()
    require(remotes in ([], [b"origin"]), "Unexpected remote")
    if remotes:
        for mode in ([], ["--push"]):
            urls = git("remote", "get-url", *mode, "--all", "origin").splitlines()
            require(len(urls) == 1 and re.fullmatch(
                rb"(?:https://github\.com/|git@github\.com:)nitr57/starbench-astro(?:\.git)?",
                urls[0]), "Review the origin URL")
    check_files(git_tree())
    print("Public start checked locally. Verify account ownership and server settings separately.")


def git_tree(root=ROOT, commit="HEAD", links=False):
    records = subprocess.check_output(["git", "ls-tree", "-rz", commit], cwd=root)
    modes = {b"100644", b"100755"}
    if links:
        modes.add(b"120000")
    result = {}
    for record in records.rstrip(b"\0").split(b"\0"):
        meta, name = record.split(b"\t", 1)
        mode, kind, oid = meta.split()
        require(kind == b"blob" and mode in modes, f"Review {name!r}")
        result[name.decode()] = (oid.decode(), mode == b"120000") if links else oid.decode()
    return result


def blob_id(data):
    return hashlib.sha1(b"blob %d\0" % len(data) + data).hexdigest()


def check_project(archive, expected):
    remaining = expected.copy()
    with tarfile.open(archive, "r|gz") as source:
        for member in source:
            if member.isdir():
                continue
            require(member.isfile() and member.name in remaining,
                    f"Unexpected archive member: {member.name}")
            data = source.extractfile(member).read()
            privacy(member.name, data)
            require(blob_id(data) == remaining.pop(member.name),
                    f"Source differs from checkout commit: {member.name}")
    require(not remaining, f"Missing project files: {list(remaining)[:5]}")


def sha256(path):
    require(path.is_file() and not path.is_symlink(), f"Expected a regular file: {path.name}")
    return hashlib.sha256(path.read_bytes()).hexdigest()


def check_sums(directory, manifest):
    sums = {}
    for line in manifest.read_text(encoding="utf-8").splitlines():
        if line.strip() and not line.startswith("#"):
            value, name = line.split()
            require(re.fullmatch(r"[\w.-]+", name) and name not in sums,
                    f"Bad checksum entry: {name}")
            require(sha256(directory / name) == value,
                    f"Wrong checksum: {name}")
            sums[name] = value
    require(sums, "Empty checksum list")
    return set(sums)


def record_test(archive, sources, system):
    # Bind this binary to the exact source set checked on its runner, including on reruns.
    if archive.suffix == ".AppImage":
        require(system == "linux", "The AppImage must pass the Linux package checks")
        system = "appimage"
    manifest = sources / "SOURCE-SHA256SUMS"
    receipt = archive.parent / f"CHECKED-{system}.sha256"
    receipt.write_bytes("".join(f"{sha256(p)}  {p.name}\n" for p in (archive, manifest)).encode())


def check_release(directory, tag):
    require(re.fullmatch(r"v\d+\.\d+\.\d+", tag), "Unexpected release tag")
    prefix = f"starbench-{tag[1:]}-"
    project = "starbench-source.tar.gz"
    sources = "SOURCE-SHA256SUMS"
    qt = check_sums(directory, ROOT / "packaging/qt-sources.sha256")
    archives = qt | {project, prefix + "third-party-sources.tar.xz"}
    require(check_sums(directory, directory / sources) == archives, "Wrong release sources")
    check_project(directory / project, git_tree())
    expected = archives | {sources}
    for system, suffix in PACKAGES.items():
        receipt = f"CHECKED-{system}.sha256"
        require(check_sums(directory, directory / receipt) == {prefix + suffix, sources},
                f"Wrong tested files for {system}")
        expected.update({prefix + suffix, receipt})
    require({p.name for p in directory.iterdir()} == expected, "Unexpected release files")


def check_sources(directory, build, system):
    qt = check_sums(directory, ROOT / "packaging/qt-sources.sha256")
    project = "starbench-source.tar.gz"
    check_project(directory / project, git_tree())
    third, = directory.glob("starbench-*-third-party-sources.tar.xz")
    if system:
        require(check_sums(directory, directory / "SOURCE-SHA256SUMS") ==
                qt | {project, third.name}, "Incomplete source checksums")
    used = check_libraries(third, build / "third-party-sources/sources.txt", system)
    for lib in LIBRARIES | (set() if system == "macos" else GPU):
        require(any(f == lib or f.startswith(lib + "-") for f in used), f"Missing {lib}")
    return used


def check_checkout(source, commit):
    require(git("-C", source, "rev-parse", "HEAD").decode().strip() == commit,
            f"Wrong dependency revision: {source}")
    require(not git("-C", source, "status", "--porcelain", "--untracked-files=normal"),
            f"Modified dependency: {source}")


def matches_source(source, name, data, expected):
    if blob_id(data) == expected:
        return True
    # libtiff and zstd require CRLF on checkout for some Windows build files. Only
    # accept the exact conversion specified in the checked dependency's index.
    if b"\r\n" not in data or b"\n" in data.replace(b"\r\n", b""):
        return False
    attr = git("-C", source, "check-attr", "--cached", "-z", "eol", "--", name)
    return (attr == name.encode() + b"\0eol\0crlf\0" and
            blob_id(data.replace(b"\r\n", b"\n")) == expected)


def check_credits(folder, name, data):
    if folder.startswith("libxisf-") and name == "libxisf.cpp":
        require(XISF_CREDIT.encode() in data, "Review libXISF copyright")
    if folder.startswith("vulkan-headers-") and re.fullmatch(
            r"include/(vulkan/(vk_platform|vulkan_core|vulkan_win32)|vk_video/[^/]+)\.h", name):
        credit = KHRONOS[0] if name.endswith("/vk_platform.h") else KHRONOS[1]
        require(credit.encode() in data and b"SPDX-License-Identifier: Apache-2.0" in data,
                f"Review Vulkan header licence: {name}")


def check_libraries(third, manifest, system=None):
    # Compare every tracked blob, including links, against the platform's pinned commits.
    # macOS uses only a subset of the shared archive.
    trees = {}
    rows = []
    licences = {}
    checkouts = {}
    for row in manifest.read_text(encoding="utf-8").splitlines():
        folder, source, commit, title, version, upstream = row.split("|")
        require(re.fullmatch("[a-f0-9]{40}", commit), f"Missing revision for {title}")
        require(folder not in trees, f"Duplicate dependency: {folder}")
        check_checkout(source, commit)
        checkouts[folder] = source
        trees[folder] = git_tree(source, commit, links=True)
        row = f"{folder}/\n    {title} {version}\n    from {upstream}\n"
        rows.append(row if commit in version else row + f"    commit {commit}\n")
        for lib in LIBRARIES | GPU:
            if folder.startswith(lib + "-"):
                for path in (LICENCES / lib).rglob("*"):
                    # glslang's derived credits are checked separately by glslang-notices.py;
                    # the texts in INCLUDED-CODE.txt of LibRaw and libtiff come from no file of
                    # their own.
                    if path.is_file() and path not in (
                            LICENCES / "glslang/COPYRIGHT.txt",
                            LICENCES / "libraw/INCLUDED-CODE.txt",
                            LICENCES / "libtiff/INCLUDED-CODE.txt"):
                        licences[folder, path.relative_to(LICENCES / lib).as_posix()] = path
    readme = None
    prefix = third.name.removesuffix(".tar.xz")
    with tarfile.open(third, "r|xz") as archive:
        for member in archive:
            parts = PurePosixPath(member.name).parts
            require(parts and parts[0] == prefix and ".." not in parts, "Unexpected source root")
            if member.isdir():
                continue
            require(member.isfile() or member.issym(), "Unexpected source member")
            if parts[1:] == ("README.txt",):
                require(member.isfile() and readme is None, "Invalid source README")
                readme = archive.extractfile(member).read().decode()
                continue
            require(len(parts) >= 3 and ".." not in parts, "Unexpected source layout")
            if parts[1] not in trees:
                require(system == "macos" and any(parts[1].startswith(lib + "-") for lib in GPU),
                        f"Unknown third-party source: {parts[1]}")
                continue
            name = "/".join(parts[2:])
            data = (member.linkname.encode() if member.issym()
                    else archive.extractfile(member).read())
            expected = trees[parts[1]].pop(name, None)
            require(expected and member.issym() == expected[1] and
                    matches_source(checkouts[parts[1]], name, data, expected[0]),
                    f"Unexpected third-party source: {member.name}")
            check_credits(parts[1], name, data)
            licence = licences.pop((parts[1], name), None)
            if licence:
                require(contents(licence).strip() == data.replace(b"\r\n", b"\n").strip(),
                        f"Licence differs from source: {member.name}")
    for folder, remaining in trees.items():
        require(not remaining, f"Incomplete sources for {folder}")
    require(not licences, f"Missing licence files: {list(licences)}")
    for row in rows:
        require(readme and readme.count(row) == 1, f"Missing source attribution: {row}")
    return set(trees)


def check_notices(folder, system, used):
    if system == "windows":
        guide = "README-WINDOWS.txt"
        require(contents(ROOT / "packaging" / guide) == contents(folder / guide),
                f"Wrong {guide}")
    for source, target in [("LICENSE", "LICENSE.txt"), ("AUTHORS", "AUTHORS.txt")]:
        require(contents(ROOT / source) == contents(folder / target), f"Wrong {target}")
    for path in ("CC-BY-4.0.txt", "CC-BY-SA-4.0.txt", "CC-BY-NC-SA-4.0.txt",
                 "reference-spectra.txt", "LGPL-3.0.txt", "qt/THIRD-PARTY-CODE-IN-QT.txt"):
        require(contents(LICENCES / path) == contents(folder / "licenses" / path),
                f"Wrong {path}")
    text = (folder / "THIRD-PARTY-NOTICES.txt").read_text(encoding="utf-8")
    words = " ".join(text.split())
    qt_texts = ["qt/BSD-3-Clause.txt"] if "qttranslations-everywhere-src-" in words else []
    if system == "windows":  # Qt's start-up code is compiled into the program.
        qt_texts.append("qt/QtEntryPoint.txt")
    for path in qt_texts:
        require("licenses/" + path in words and
                contents(LICENCES / path) == contents(folder / "licenses" / path), f"Wrong {path}")
    credits = [] if system == "macos" else [*KHRONOS, "Apache-2.0 for the C headers"]
    for phrase in ["Copyright (C) The Qt Company Ltd.", "LGPL-3.0", "licenses/LGPL-3.0.txt",
                   "LICENSE.txt", "CC-BY-SA-4.0", "10.25039/CIE.DS.etgmuqt5",
                   "Raspberry Pi Ltd", "accessories/images/hq.png", "CC-BY-NC-SA-4.0",
                   "Rochester Institute of Technology", "gujinwei.org/research/camspec",
                   "Kolari Vision", "Polletta", "Pickles", "10.1086/132749",
                   "10.25039/CIE.DS.hjfjmt59", "10.17909/t9-khb7-4049", "M. Montalto",
                   "https://arxiv.org/abs/2302.03700v2", "CC-BY-4.0",
                   "user-supplied local table", "E. E. Mamajek", "10.26093/cds/aladin/3a4t-avb",
                   "https://www1.phys.vt.edu/~halpha/ack.html", "CC BY-NC 3.0 IGO", "OpenNGC",
                   "https://opendatacommons.org/licenses/odbl/1-0/",
                   "the work of the Independent JPEG Group", "The FreeType Project",
                   "reverse engineer the program to debug changes to Qt",
                   "qtbase-everywhere-src-", XISF_CREDIT, *credits, *used]:
        require(phrase in words, f"Missing package attribution or source: {phrase}")
    libraries = LIBRARIES | {"noto-serif"} | (set() if system == "macos" else GPU)
    appended = [ROOT / "app/fonts/LICENSE.txt",
                ROOT / "data/curves/siril-spcc-database/README.md",
                LICENCES / "CC-BY-NC-SA-4.0.txt"]
    for lib in libraries:
        copies = [p for p in (LICENCES / lib).rglob("*") if p.is_file()]
        require(copies, f"Missing licence inventory for {lib}")
        appended.extend(copies)
    for path in appended:
        body = path.read_text(encoding="utf-8").strip()
        require(body and body in text, f"Missing or incomplete licence text: {path.name}")
    return text


def check_locations(text, repository, run, tag, used=()):
    words = " ".join(text.split())
    if not repository and not run:
        # A local recheck can verify agreement between links without access to Actions.
        match = re.search(r"https://github\.com/([\w.-]+/[\w.-]+)/actions/runs/(\d+)", words)
        require(match, "Missing Actions run URL")
        repository, run = match.groups()
        release = re.search(r"/releases/tag/(v\d+\.\d+\.\d+) or the starbench-sources", words)
        tag = release[1] if release else ""
    require(re.fullmatch(r"[\w.-]+/[\w.-]+", repository) and re.fullmatch(r"[1-9]\d*", run),
            "Expected the GitHub project and run ID")
    base = f"https://github.com/{repository}"
    location = f"{base}/actions/runs/{run}"
    if tag:
        require(re.fullmatch(r"v\d+\.\d+\.\d+", tag), "Unexpected release tag")
        location = f"{base}/releases/tag/{tag} or the starbench-sources artifact at {location}"
    for prefix in ("Source code of this package: ", "third-party-sources.tar.xz, at ",
                   "copies of these archives: "):
        require(re.search(re.escape(prefix + location) + r"(?=[;, ]|\. |$)", words),
                f"Wrong source location after {prefix.strip()}")
    version = re.escape(tag[1:]) if tag else r"\d+\.\d+\.\d+"
    folders = set(used)
    for lib in used:
        if lib.startswith("libxisf-"):
            folders.update({lib + "/lz4", lib + "/pugixml"})
    for folder in folders:
        require(re.search(r"folder " + re.escape(folder) +
                          rf" of starbench-{version}-third-party-sources\.tar\.xz, at " +
                          re.escape(location) + r"(?=[;, ]|\. |$)", words),
                f"Wrong attribution or source location for {folder}")


def qt_inventory(root, build, text):
    # Reuse the module classifications from deployment, then check the signed bytes.
    manifest = build / "package/qt-files.txt"
    qt = {}
    archives = {line.split()[1] for line in (ROOT / "packaging/qt-sources.sha256").read_text(
        encoding="utf-8").splitlines() if line and not line.startswith("#")}
    for row in manifest.read_text(encoding="utf-8").splitlines():
        module, sha, name = row.split("|")
        path = root / name
        require(not Path(name).is_absolute() and ".." not in Path(name).parts and
                path.resolve().is_relative_to(root.resolve()) and path not in qt,
                "Invalid or duplicate Qt entry")
        require(any(a.startswith(module + "-everywhere-src-") and a in text for a in archives),
                f"Missing Qt source reference: {module}")
        require(hashlib.sha256(path.read_bytes()).hexdigest() == sha, f"Changed Qt file: {name}")
        qt[path] = module
    require("qtbase" in qt.values(), "Empty or incomplete Qt inventory")
    return qt


def check_binaries(root, system, build, text):
    root = root.resolve()
    qt = qt_inventory(root, build, text)
    pinned = set()
    if system == "linux" and (root / "AppRun").exists():
        pinned = check_appimage(root)
    inventory = []
    for path in sorted(root.rglob("*")):
        name = path.name
        if path.is_symlink():
            if (system == "macos" and path == root / "Applications" and
                    path.readlink() == Path("/Applications")):
                continue
            require(path.exists() and path.resolve().is_relative_to(root.resolve()),
                    f"Broken or external package link: {name}")
        if not path.is_file():
            if name.endswith(".framework"):
                require(any(path in q.parents for q in qt), f"Unknown framework: {name}")
            continue
        require(path.resolve().is_relative_to(root.resolve()), "File outside the package")
        # Only the three original, hash-verified launcher archives may be nested.
        if path in pinned:
            continue
        data = path.read_bytes()
        relative = path.relative_to(root).as_posix()
        privacy(relative, data, qt_binary=path in qt or path.resolve() in qt)
        if system == "windows":
            # Even a DLL in a recognised plugin folder must be a Qt DLL.
            if path.suffix.lower() == ".dll":
                require(path in qt and name.lower().startswith("q"),
                        f"Unexpected Windows library: {relative}")
            if (path.suffix.lower() in {".exe", ".msi", ".msm", ".msu", ".cab"} or
                    (data.startswith(b"MZ") and path not in qt)):
                require(relative.lower() in {"starbench.exe", "starbench-cli.exe"},
                        f"Unexpected Windows executable or installer: {relative}")
        if path in qt:
            terms = ("BSD-3-Clause, licenses/qt/BSD-3-Clause.txt" if qt[path] == "qttranslations"
                     else "LGPL-3.0, licenses/qt")
            licence = f"{qt[path]} ({terms})"
        elif system == "linux" and ICU.fullmatch(relative):
            terms = root / "licenses/ICU-LICENSE.txt"
            require("ICU-LICENSE.txt" in text and name in text and "ICU 73.2 (" in text and
                    path.resolve().name.endswith(".so.73.2") and
                    contents(terms) == contents(LICENCES / "ICU-73.2.txt"),
                    "Review ICU version and terms")
            licence = "licenses/ICU-LICENSE.txt"
        elif path.is_symlink() and path.resolve() in qt:
            licence = f"{qt[path.resolve()]} (alias)"
        elif re.search(r"\.(?:so(?:\.|$)|dll$|dylib$|a$|lib$|pyd$)", name, re.I):
            raise ValueError(f"Unaccounted library: {relative}")
        elif system == "linux" and data.startswith(b"\x7fELF"):
            require(relative in {"bin/starbench", "bin/starbench-cli"},
                    f"Unexpected ELF binary: {relative}")
            continue
        elif system == "macos" and data[:4] in (b"\xcf\xfa\xed\xfe", b"\xca\xfe\xba\xbe",
                                               b"\xca\xfe\xba\xbf"):
            require(relative in {"Starbench.app/Contents/MacOS/Starbench",
                                 "Starbench.app/Contents/MacOS/starbench-cli"},
                    f"Unexpected Mach-O binary: {relative}")
            continue
        else:
            continue
        inventory.append(f"{hashlib.sha256(data).hexdigest()}  {relative}  {licence}")
    return inventory


def check_contents(work, system, build, used):
    if system == "macos":
        root = work
        resources = work / "Starbench.app/Contents/Resources"
        inner = check_notices(resources, system, used)
        curves = resources / "curves"
    else:
        root, = work.glob("starbench-*/")
        curves = root / "share/starbench/curves"
    text = check_notices(root, system, used)
    if system == "macos":
        require(inner == text, "Bundle and disk image notices differ")
    original = ROOT / "data/curves"
    for tree in (curves, original):
        for path in tree.rglob("*"):
            if path.is_file():
                relative = path.relative_to(tree)
                require(contents(original / relative) == contents(curves / relative),
                        f"Unexpected packaged curve: {relative}")
    for library in sorted(used):
        print(f"Compiled in: {library} (THIRD-PARTY-NOTICES.txt)")
    for row in check_binaries(root, system, build, text):
        print(row)
    return text


def check_appimage(root):
    recipe = ROOT / "packaging/appimage"
    sources = root / "runtime-sources"
    pins = recipe / "sources.sha256"
    archives = check_sums(sources, pins)
    require({p.name for p in sources.iterdir()} ==
            archives | {"build-runtime.sh", "sources.sha256"}, "Unexpected launcher sources")
    for path in ("sources.sha256", "build-runtime.sh"):
        require(contents(sources / path) == contents(recipe / path), f"Wrong {path}")
    require(contents(root / "AppRun") == contents(recipe / "AppRun") and
            contents(root / "README-AppImage.txt") == contents(recipe / "README.txt"),
            "Wrong AppImage launcher or instructions")
    for path in ("runtime.txt", "squashfuse.txt", "libfuse.txt", "LGPL-2.1.txt"):
        require(contents(root / "licenses/appimage" / path), f"Missing {path}")
    return {sources / name for name in archives}


def check_imports(binary, output, shipped, system32):
    # DUMPBIN /DEPENDENTS lists both normal and delay-load dependencies, one DLL per line.
    names = {line.strip().lower() for line in output.splitlines()
             if re.fullmatch(r"\s*[^\s]+\.dll\s*", line, re.I)}
    require(names and all(re.fullmatch(r"[a-z0-9._+-]+\.dll", n) for n in names),
            f"Cannot read DLL dependencies of {binary}")
    if binary.lower() == "starbench.exe":
        require("qt6core.dll" in names, "Missing Qt Core import in the graphical program")
    runtime = set()
    for name in sorted(names):
        if name.startswith("qt6"):
            require(name in shipped, f"Missing Qt dependency of {binary}: {name}")
        if name == "msvcrt.dll":
            continue  # System CRT, distinct from versioned MSVC redistributables.
        if name == "ucrtbased.dll" or name.startswith(
                ("msvcp", "msvcr", "vcruntime", "concrt", "vcomp", "vccorlib")):
            require(re.fullmatch(r"(?:msvcp|vcruntime|concrt)140(?:_[a-z0-9_]+)?\.dll", name)
                    and not name.endswith("d.dll") and name not in shipped and name in system32,
                    f"Review Windows runtime dependency of {binary}: {name}")
            runtime.add(name)
    return runtime


def check_windows_imports(root):
    installer = Path(os.environ["ProgramFiles(x86)"]) / "Microsoft Visual Studio/Installer"
    vswhere = installer / "vswhere.exe"
    tools = subprocess.check_output(
        [vswhere, "-latest", "-products", "*", "-requires",
         "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-find",
         r"VC\Tools\MSVC\*\bin\Hostx64\x64\dumpbin.exe", "-utf8"], encoding="utf-8-sig")
    paths = [Path(p) for p in tools.splitlines() if p.strip()]
    require(paths, "Cannot find the MSVC dependency inspector")
    inspector = max(paths, key=lambda p: tuple(map(int, p.parents[3].name.split("."))))
    system32 = {p.name.lower() for p in (Path(os.environ["SystemRoot"]) / "System32").glob("*.dll")}
    shipped = {p.name.lower() for p in root.glob("*.dll")}
    runtime = set()
    for path in sorted(root.rglob("*")):
        if path.suffix.lower() not in {".dll", ".exe"}:
            continue
        output = subprocess.check_output([inspector, "/NOLOGO", "/DEPENDENTS", path],
                                         errors="replace")
        used = check_imports(path.name, output, shipped, system32)
        runtime.update(used)
        print(f"{path.relative_to(root)} external VC runtime: {', '.join(sorted(used))}")
    require(runtime, "No external Microsoft runtime imports found")


def check_package(work, system, build, used):
    text = check_contents(work, system, build, used)
    if system == "windows" and os.name == "nt":
        root, = work.glob("starbench-*/")
        check_windows_imports(root)
    ref = os.environ.get("GITHUB_REF", "")
    tag = ref.removeprefix("refs/tags/") if ref.startswith("refs/tags/") else ""
    check_locations(text, os.environ.get("GITHUB_REPOSITORY", ""),
                    os.environ.get("GITHUB_RUN_ID", ""), tag, used)


def check_retention(packages, sources):
    # Sources are uploaded first. Allow for the time spent building and testing packages.
    require(0 < packages < sources, "Keep sources longer than packages (positive days)")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--retention", type=int, nargs=2, metavar=("PACKAGE", "SOURCE"))
    parser.add_argument("--public", action="store_true", help="reject unresolved data rights")
    parser.add_argument("--preview", action="store_true", help="simulate a public source archive")
    parser.add_argument("--files", action="store_true", help="preview project file checks")
    parser.add_argument("--public-start", metavar="TREE", help="verify the new root before push")
    parser.add_argument("--sources", type=Path)
    parser.add_argument("--build", type=Path)
    parser.add_argument("--package", type=Path)
    parser.add_argument("--tested-archive", type=Path)
    parser.add_argument("--release-files", type=Path)
    parser.add_argument("--tag")
    parser.add_argument("--system", choices=("linux", "windows", "macos"))
    args = parser.parse_args()
    if args.retention:
        check_retention(*args.retention)
    if bool(args.release_files) != bool(args.tag):
        parser.error("pair --release-files with --tag")
    if args.tested_archive and not args.package:
        parser.error("--tested-archive requires --package")
    if bool(args.sources) != bool(args.build) or bool(args.package) != bool(args.system):
        parser.error("pair --sources with --build and --package with --system")
    if args.package and not args.sources:
        parser.error("packages require their sources")
    if args.preview and args.public_start is not None:
        parser.error("check the working preview and the committed public start separately")
    data_inventory(args.public or args.preview or args.public_start is not None)
    if args.preview:
        preview_public_tree()
    if args.release_files:
        check_release(args.release_files, args.tag)
    if args.public_start is not None:
        check_public_start(args.public_start)
    elif args.files and not args.preview:
        check_files()
    if args.sources:
        used = check_sources(args.sources, args.build, args.system)
        if args.package:
            if args.tested_archive and args.tested_archive.suffix == ".AppImage":
                root = args.package / args.tested_archive.stem
                require((root / "AppRun").is_file(), "Missing AppImage launcher")
            check_package(args.package, args.system, args.build, used)
            if args.tested_archive:
                record_test(args.tested_archive, args.sources, args.system)


if __name__ == "__main__":
    try:
        main()
    except subprocess.CalledProcessError:
        raise SystemExit("Compliance check failed: cannot read the Git checkout") from None
    except (ValueError, OSError, tarfile.TarError) as error:
        raise SystemExit(f"Compliance check failed: {error}") from error
