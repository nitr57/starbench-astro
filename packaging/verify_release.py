# SPDX-License-Identifier: GPL-3.0-or-later
"""Check a downloaded release against its checked-out tag, without executing its binaries."""

import argparse
from pathlib import Path
import re
import subprocess
import tarfile
import zipfile

import compliance as check
from compliance import require


REPOSITORY = "nitr57/starbench-astro"
NOTICE = "THIRD-PARTY-NOTICES.txt"


def fetch(directory, tag, names):
    # Use only the fixed list from the checkout. Never turn remote checksum entries into paths.
    require(all(re.fullmatch(r"[a-zA-Z0-9][a-zA-Z0-9._-]*", name) for name in names),
            "Invalid asset name")
    directory.mkdir()
    for name in sorted(names):
        url = f"https://github.com/{REPOSITORY}/releases/download/{tag}/{name}"
        subprocess.run(["curl", "--disable", "--fail", "--silent", "--show-error", "--location",
                        "--proto", "=https", "--proto-redir", "=https", "--max-time", "600",
                        "--output", str(directory / name), url], check=True)


def read_member(archive, name):
    # Read a single text member without extracting any paths into the working directory.
    if archive.suffix == ".zip":
        with zipfile.ZipFile(archive) as source:
            entries = [item for item in source.infolist() if item.filename == name]
            require(len(entries) == 1 and entries[0].file_size <= 4_000_000,
                    f"Missing, duplicate or oversized {name}")
            return source.read(entries[0]).decode("utf-8")
    with tarfile.open(archive, "r|*") as source:
        text = None
        for member in source:
            if member.name == name:
                require(text is None and member.isfile() and member.size <= 4_000_000,
                        f"Invalid or duplicate {name}")
                text = source.extractfile(member).read().decode("utf-8")
        require(text is not None, f"Missing {name}")
        return text


def check_references(text, system, tag, run, folders, qt):
    used = set()
    for lib in check.LIBRARIES | (set() if system == "macos" else check.GPU):
        matches = [f for f in folders if f.startswith(lib + "-")]
        require(len(matches) == 1, f"Missing or ambiguous source for {lib}")
        used.add(matches[0])
    check.check_locations(text, REPOSITORY, run, tag, used)
    require(f"starbench-{tag[1:]}-third-party-sources.tar.xz" in text,
            "Unexpected version of the dependency archive")
    for archive in qt:
        if system == "linux" or not archive.startswith("qtwayland-"):
            require(archive in text, f"Missing Qt source link for {archive}")


def verify(directory, tag, run, volume=None, download=False, trusted_sums=None):
    require(re.fullmatch(r"v[0-9]+\.[0-9]+\.[0-9]+", tag), "Expected vX.Y.Z")
    require(re.fullmatch(r"[1-9][0-9]*", run), "Expected the release run ID from its URL")
    require(check.git("rev-parse", "HEAD") ==
            check.git("rev-parse", "--verify", f"refs/tags/{tag}^{{commit}}"),
            "Check out the reviewed tag before verifying its downloads")
    prefix = f"starbench-{tag[1:]}-"
    third = prefix + "third-party-sources"
    packages = {key: prefix + suffix for key, suffix in check.PACKAGES.items()}
    pins = check.ROOT / "packaging/qt-sources.sha256"
    qt = {line.split()[1] for line in pins.read_text(encoding="utf-8").splitlines()
          if line.strip() and not line.startswith("#")}
    names = qt | set(packages.values()) | {"starbench-source.tar.gz", third + ".tar.xz"}
    if download:
        fetch(directory, tag, names | {"SHA256SUMS"})
    sums = directory / "SHA256SUMS"
    require({p.name for p in directory.iterdir()} == names | {sums.name} and
            all(p.is_file() and not p.is_symlink() for p in directory.iterdir()),
            "Expected only the release files and SHA256SUMS")
    if trusted_sums:
        require(sums.read_bytes() == trusted_sums.read_bytes(), "Different draft checksums")
    require(check.check_sums(directory, sums) == names, "Incomplete release checksums")
    check.check_sums(directory, pins)
    check.check_project(directory / "starbench-source.tar.gz", check.git_tree())
    # Inspect the launcher without running downloaded code. The Linux job checks the
    # extracted files, then binds this exact image to the source checksums.
    with (directory / packages["appimage"]).open("rb") as image:
        header = image.read(20)
    require(header.startswith(b"\x7fELF\x02\x01\x01") and header[8:11] == b"AI\x02"
            and header[18:20] == b"\x3e\x00", "Expected an x86-64 Type 2 AppImage")
    readme = read_member(directory / (third + ".tar.xz"), third + "/README.txt")
    folders = re.findall(r"^([a-z0-9.-]+)/$", readme, re.M)
    for system in ("linux", "windows"):
        path = directory / packages[system]
        root = path.name.removesuffix(".tar.gz").removesuffix(".zip")
        text = read_member(path, root + "/" + NOTICE)
        check_references(text, system, tag, run, folders, qt)
    if volume:
        outer = (volume / NOTICE).read_text(encoding="utf-8")
        inner = volume / "Starbench.app/Contents/Resources" / NOTICE
        require(outer == inner.read_text(encoding="utf-8"), "Different macOS notices")
        check_references(outer, "macos", tag, run, folders, qt)
    else:
        print("DMG checksum only. Check the mounted image on macOS with --macos-volume.")
    print("Release file hashes, project source and inspected source references agree.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--tag", required=True)
    parser.add_argument("--run", required=True, help="numeric ID of the release workflow run")
    parser.add_argument("--macos-volume", type=Path, help="read-only mount of the downloaded DMG")
    parser.add_argument("--fetch", action="store_true", help="download to a new directory via curl")
    parser.add_argument("--trusted-sums", type=Path, help="SHA256SUMS kept from the reviewed draft")
    args = parser.parse_args()
    try:
        verify(args.directory, args.tag, args.run, args.macos_volume, args.fetch, args.trusted_sums)
    except (OSError, ValueError, tarfile.TarError, zipfile.BadZipFile,
            subprocess.CalledProcessError) as error:
        raise SystemExit(f"Release verification failed: {error}") from error
