# SPDX-License-Identifier: GPL-3.0-or-later
"""Offline regression tests for the publication checks."""

from datetime import datetime, timedelta, timezone
import hashlib
import io
import json
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import tarfile
import unittest
import zipfile
from unittest.mock import patch

import artifact_retention as retention
import compliance as check
import verify_release as release


class ComplianceTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)

    def test_inventory(self):
        check.data_inventory(False)
        data = json.loads(check.ASSETS.read_text(encoding="utf-8"))
        group = data["groups"]["cie"]
        manifest = self.root / "inventory.json"
        with patch.object(check, "ASSETS", manifest):
            group["licence"] = "NOASSERTION"
            manifest.write_text(json.dumps(data))
            with self.assertRaisesRegex(ValueError, "Redistribution unresolved: .*cie"):
                check.data_inventory(True)
            group["sha256"] = "0" * 64
            manifest.write_text(json.dumps(data))
            with self.assertRaisesRegex(ValueError, "Review changes in cie"):
                check.data_inventory(False)
            group["files"].pop()
            manifest.write_text(json.dumps(data))
            with self.assertRaisesRegex(ValueError, "Update data inventory"):
                check.data_inventory(False)

    def test_public_inventory_keeps_temperature_data_external(self):
        check.data_inventory(True)
        for path in ("star-colour/bp-rp.csv", "data/EEM_dwarf_UBVIJHK_colors_Teff.txt"):
            with self.assertRaisesRegex(ValueError, "Do not distribute local temperature"):
                check.privacy(path, b"example")

    def test_optional_profiles_cannot_be_bundled(self):
        for path in ("starbench/Sony_IMX411_mono.json", "starbench/Sony_IMX174_mono.json",
                     "rit/osc_sensors/Nikon.D3.json", "siril-spcc-database/archive.tar.gz",
                     "siril-spcc-database/osc_sensors/Canon_EOS600D.json"):
            with self.assertRaisesRegex(ValueError, "Do not bundle"):
                check.check_basic_curves(["data/curves/" + path])

    def test_all_spcc_profile_types_are_recognised_outside_the_collection(self):
        for kind in ("MONO_SENSOR", "OSC_SENSOR", "MONO_FILTER", "OSC_FILTER", "OSC_LPF", "WB_REF"):
            profile = json.dumps([{"type": kind, "wavelength": {"value": [1]}}]).encode()
            with self.subTest(kind=kind), self.assertRaisesRegex(ValueError, "SPCC"):
                check.privacy("docs/extra.json", profile)

    def test_moved_profiles_tables_and_archives(self):
        profile = json.dumps([{"type": "OSC_SENSOR", "wavelength": {"value": [1]}}]).encode()
        for name in ("extra.json", "docs/reference.bin", "data/curves/starbench/README.md",
                     "share/starbench/curves/siril-spcc-database/osc_sensors/extra.JSON"):
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, "SPCC"):
                check.privacy(name, profile)
        for prefix in ("data/", "share/starbench/", "Starbench.app/Contents/Resources/"):
            check.privacy(prefix + "curves/siril-spcc-database/osc_sensors/Sony_IMX477.json",
                          profile)
        with self.assertRaisesRegex(ValueError, "stellar sequence"):
            check.privacy("notes.dat", b"\xef\xbb\xbf#SpT Teff A B C D E F G H I Bp-Rp\n")
        check.privacy("instructions.md", b"Look for the heading #SpT Teff and Bp-Rp.\n")
        for signature in (b"PK\x03\x04", b"\x1f\x8b\x08", b"\0" * 257 + b"ustar", b"\xfd7zXZ\0"):
            with self.assertRaisesRegex(ValueError, "nested archive"):
                check.privacy("backup.dat", signature + b"example")

    def test_public_preview(self):
        (self.root / "source").write_bytes(b"preview")
        (self.root / "new").write_bytes(b"new")
        with patch.object(check, "ROOT", self.root), patch.object(
                check, "git", return_value=b"source\0deleted\0new\0") as git:
            check.preview_public_tree()
            self.assertEqual({p.name for p in self.root.iterdir()}, {"source", "new"})
            self.assertEqual(check.check_files(), {"source": check.blob_id(b"preview"),
                                                   "new": check.blob_id(b"new")})
            git.return_value = b"source\0SOURCE\0"
            (self.root / "SOURCE").write_bytes(b"second")
            with self.assertRaisesRegex(ValueError, "collision"):
                check.preview_public_tree()
            self.assertTrue(all(call.args[0] == "ls-files" for call in git.call_args_list))

    def test_retention(self):
        for days in (30, 7):
            check.check_retention(days, 35)
        for pair in ((0, 35), (-1, 35), (35, 35), (36, 35), (30, 0)):
            with self.subTest(pair=pair), self.assertRaisesRegex(ValueError, "longer"):
                check.check_retention(*pair)

    def test_package_lifetime_on_reruns_and_repository_limits(self):
        first = datetime(2026, 1, 1, tzinfo=timezone.utc)
        end = first + timedelta(days=35)
        self.assertEqual(retention.package_days(30, end, first), 30)
        self.assertEqual(retention.package_days(30, end, first + timedelta(days=10)), 24)
        self.assertEqual(retention.package_days(7, end, first + timedelta(days=10)), 7)
        self.assertEqual(retention.package_days(7, end, first + timedelta(days=30)), 4)
        self.assertEqual(retention.package_days(30, first + timedelta(days=10), first), 9)
        for remaining in (timedelta(days=-1), timedelta(), timedelta(days=1, minutes=59)):
            with self.subTest(remaining=remaining), self.assertRaises(ValueError):
                retention.package_days(30, first + remaining, first)

    def test_artifact_must_be_live_and_match_the_download(self):
        source = {"id": 123, "workflow_run": {"id": 45}, "name": "starbench-sources",
                  "expired": False, "expires_at": "2026-02-05T00:00:00Z"}
        with patch.object(retention, "metadata") as lookup:
            lookup.return_value = source
            self.assertEqual(retention.expiry("123", "starbench-sources", "45"),
                             datetime(2026, 2, 5, tzinfo=timezone.utc))
            lookup.assert_called_once_with("123")
            for change in ({"id": 124}, {"name": "other"}, {"workflow_run": {"id": 46}},
                           {"expired": True}, {"expired": None}, {"expires_at": None},
                           {"expires_at": "bad"}, {"expires_at": "2026-02-05T00:00:00"}):
                lookup.return_value = {**source, **change}
                with self.subTest(change=change), self.assertRaises(ValueError):
                    retention.expiry("123", "starbench-sources", "45")
            lookup.return_value = {}
            with self.assertRaises(ValueError):
                retention.expiry("123", "starbench-sources", "45")

    def test_unavailable_source_stops_the_upload(self):
        with patch.dict(os.environ, GITHUB_REPOSITORY="example/project", GITHUB_TOKEN="test"), \
                patch.object(retention, "sleep") as sleep, \
                patch.object(retention, "HTTPSConnection") as connect:
            with self.assertRaisesRegex(ValueError, "artifact ID"):
                retention.metadata("")
            connect.assert_not_called()
            connection = connect.return_value
            connection.getresponse.return_value.status = 404
            with self.assertRaisesRegex(ValueError, "HTTP 404"):
                retention.metadata("123")
            self.assertEqual(connection.request.call_args.args,
                             ("GET", "/repos/example/project/actions/artifacts/123"))
            self.assertEqual([call.args[0] for call in sleep.call_args_list],
                             list(retention.WAITS))
            self.assertEqual(connection.request.call_count, len(retention.WAITS) + 1)

    def test_new_upload_may_be_listed_late(self):
        def answer(status):
            result = io.BytesIO(b'{"id": 123}')
            result.status = status
            return result

        with patch.dict(os.environ, GITHUB_REPOSITORY="example/project", GITHUB_TOKEN="test"), \
                patch.object(retention, "sleep") as sleep, \
                patch.object(retention, "HTTPSConnection") as connect:
            replies = connect.return_value.getresponse
            replies.side_effect = [answer(404), answer(404), answer(200)]
            self.assertEqual(retention.metadata("123"), {"id": 123})
            self.assertEqual(sleep.call_count, 2)
            # Only a missing artifact is asked for again.
            for status in (401, 403, 500):
                sleep.reset_mock()
                replies.side_effect = [answer(status)]
                with self.subTest(status=status), \
                        self.assertRaisesRegex(ValueError, f"HTTP {status}"):
                    retention.metadata("123")
                sleep.assert_not_called()

    def test_actual_package_expiry(self):
        now = datetime(2026, 1, 11, tzinfo=timezone.utc)
        end = now + timedelta(days=25)
        retention.check_upload(end, now + timedelta(days=24, minutes=30), now)
        for package in (now, end, end + timedelta(days=5)):
            with self.subTest(package=package), self.assertRaisesRegex(ValueError, "immediately"):
                retention.check_upload(end, package, now)

    def test_rerun_checks_the_same_artifact_before_and_after_upload(self):
        source = {"id": 123, "workflow_run": {"id": 45}, "name": "starbench-sources",
                  "expired": False, "expires_at": "2026-02-05T00:00:00Z"}
        package = {**source, "id": 456, "name": "example.zip",
                   "expires_at": "2026-02-04T00:05:00Z"}
        output = self.root / "output"
        with patch.dict(os.environ, GITHUB_RUN_ID="45", GITHUB_OUTPUT=str(output),
                        GITHUB_TOKEN="test", GITHUB_REPOSITORY="example/project"), \
                patch.object(retention, "HTTPSConnection") as connect, \
                patch.object(retention, "datetime", wraps=datetime) as clock:
            clock.now.return_value = datetime(2026, 1, 11, tzinfo=timezone.utc)
            connection = connect.return_value
            response = connection.getresponse.return_value
            response.status = 200
            response.read.side_effect = [json.dumps(item).encode()
                                         for item in (source, source, package)]
            with patch("sys.argv", ["check", "123", "--before", "30"]):
                retention.main()
            self.assertEqual(output.read_text(), "days=24\n")
            with patch("sys.argv", ["check", "123", "--after", "456", "out/example.zip"]):
                retention.main()
            self.assertEqual([call.args[1].split("/")[-1] for call in
                              connection.request.call_args_list], ["123", "123", "456"])

    def test_msvc_imports(self):
        shown = ("Dump of file Qt6Gui.dll\r\n  Image has the following dependencies:\r\n"
                 "    KERNEL32.dll\r\n    msvcrt.dll\r\n"
                 "    Qt6Core.dll\r\n    VCRUNTIME140_1.dll\r\n"
                 "  Image has the following delay load dependencies:\r\n    MSVCP140.dll\r\n")
        runtime = {"vcruntime140_1.dll", "msvcp140.dll"}
        shipped = {"qt6core.dll"}
        self.assertEqual(check.check_imports("starbench.exe", shown, shipped, runtime), runtime)
        for files, available in ((set(), runtime), (shipped | runtime, runtime),
                                 (shipped, {"vcruntime140_1.dll"})):
            with self.assertRaises(ValueError):
                check.check_imports("starbench.exe", shown, files, available)
        for name in ("msvcp140d.dll", "msvcp120.dll", "vcruntime140_1d.dll", "vcomp140.dll",
                     "ucrtbased.dll", "msvcr120.dll"):
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, "runtime"):
                check.check_imports("plugin.dll", shown + name, shipped, runtime | {name})
        with self.assertRaisesRegex(ValueError, "Cannot read"):
            check.check_imports("plugin.dll", "", shipped, runtime)

    def test_windows_dependency_inspector(self):
        package = self.root / "package"
        (package / "plugins").mkdir(parents=True)
        for binary in ("starbench.exe", "starbench-cli.exe", "Qt6Core.dll", "plugins/qtest.dll"):
            (package / binary).touch()
        (self.root / "System32").mkdir()
        (self.root / "System32/msvcp140.dll").touch()
        available = "14.4/bin/Hostx64/x64/dumpbin.exe\n14.10/bin/Hostx64/x64/dumpbin.exe"
        with patch.dict(os.environ, {"ProgramFiles(x86)": str(self.root),
                                     "SystemRoot": str(self.root)}), patch.object(
                check.subprocess, "check_output",
                side_effect=[available] + ["    Qt6Core.dll\n    MSVCP140.dll"] * 4) as run:
            check.check_windows_imports(package)
            inspected = run.call_args_list[1:]
            self.assertEqual(len(inspected), 4)
            self.assertTrue(all(call.args[0][0].parents[3].name == "14.10" for call in inspected))
            self.assertIn(package / "plugins/qtest.dll", [call.args[0][-1] for call in inspected])

    def test_project_source(self):
        archive = self.root / "source.tar.gz"
        with tarfile.open(archive, "w:gz") as source:
            entry = tarfile.TarInfo("file")
            entry.size = 3
            source.addfile(entry, io.BytesIO(b"abc"))
        expected = {"file": hashlib.sha1(b"blob 3\0abc").hexdigest()}
        check.check_project(archive, expected)
        with self.assertRaisesRegex(ValueError, "differs"):
            check.check_project(archive, {"file": "0" * 40})
        with self.assertRaisesRegex(ValueError, "Missing"):
            check.check_project(archive, {**expected, "missing": "0" * 40})

    @patch.object(check, "check_checkout")
    def test_dependency_contents(self, checkout):
        manifest = self.root / "sources.txt"
        revision = "a" * 40
        manifest.write_text(f"lib-1|src|{revision}|Library|v1|https://example.org/lib\n")
        archive = self.root / "archive.tar.xz"
        readme = (f"lib-1/\n    Library v1\n    from https://example.org/lib\n"
                  f"    commit {revision}\n").encode()
        with tarfile.open(archive, "w:xz") as source:
            for name, body in [("README.txt", readme), ("lib-1/src.cc", b"code")]:
                entry = tarfile.TarInfo("archive/" + name)
                entry.size = len(body)
                source.addfile(entry, io.BytesIO(body))
        blob = (check.blob_id(b"code"), False)
        with patch.object(check, "git_tree", return_value={"src.cc": blob}):
            self.assertEqual(check.check_libraries(archive, manifest), {"lib-1"})
        checkout.assert_called_once_with("src", revision)
        with patch.object(check, "git_tree", return_value={"src.cc": ("0" * 40, False)}):
            with self.assertRaisesRegex(ValueError, "Unexpected third-party source"):
                check.check_libraries(archive, manifest)
        tree = {"src.cc": blob, "missing.cc": blob}
        with patch.object(check, "git_tree", return_value=tree):
            with self.assertRaisesRegex(ValueError, "Incomplete sources"):
                check.check_libraries(archive, manifest)

    def test_checkout_and_line_endings(self):
        with patch.object(check, "git", return_value=b"other"):
            with self.assertRaisesRegex(ValueError, "revision"):
                check.check_checkout("src", "pin")
        with patch.object(check, "git", side_effect=[b"pin", b" M src.cpp"]):
            with self.assertRaisesRegex(ValueError, "Modified"):
                check.check_checkout("src", "pin")
        expected = check.blob_id(b"one\ntwo\n")
        data = b"one\r\ntwo\r\n"
        with patch.object(check, "git", return_value=b"f\0eol\0crlf\0"):
            self.assertTrue(check.matches_source("src", "f", data, expected))
            self.assertFalse(check.matches_source("src", "f", data + b"x", expected))
            self.assertFalse(check.matches_source("src", "f", b"one\ntwo\r\n", expected))
        with patch.object(check, "git", return_value=b"f\0eol\0unspecified\0"):
            self.assertFalse(check.matches_source("src", "f", data, expected))

    def test_qt_parser_literals_are_not_credentials(self):
        delimiter = b"-----BEGIN RSA " + b"PRIVATE KEY-----"
        check.privacy("Qt.dll", delimiter + b"\0", qt_binary=True)
        check.privacy("Qt.dll", b"/home/" + b"qt/work/qt/qtbase/", qt_binary=True)
        for data in (delimiter + b"\nexample", delimiter + b"\0ghp_" + b"x" * 36,
                     b"/home/" + b"qt/private/", b"/home/" + b"someone/work/"):
            with self.assertRaises(ValueError):
                check.privacy("Qt.dll", data, qt_binary=True)
        with self.assertRaises(ValueError):
            check.privacy("other.dll", delimiter + b"\0")

    def test_qt_build_python_is_not_a_personal_path(self):
        document = "Starbench.app/Contents/Resources/licenses/qt/qtbase-6.10.3.spdx"
        home = b"/Users/" + b"qt/"
        for tail in (b".pyenv/versions/3.12.11/bin/ -D", b".local/bin -D"):
            check.privacy(document, home + tail)
            for name, data in ((document, b"/Users/" + b"someone/" + tail),
                               ("notes.spdx", home + tail),
                               (document, home + tail.replace(b" ", b"/private "))):
                with self.assertRaises(ValueError):
                    check.privacy(name, data)
            with self.assertRaises(ValueError):
                check.privacy("Qt", home + tail, qt_binary=True)

    def test_privacy(self):
        for name in (".codex/memory/a", ".claude/reports/b", "local.key", "../settings"):
            with self.assertRaises(ValueError):
                check.privacy(name, b"")
        for home in (b"/home/", b"/Users/", b"C:\\Users\\"):
            with self.assertRaises(ValueError):
                check.privacy("example", home + b"someone/work")

    def test_upstream_header_licence_changes(self):
        header = "include/vulkan/vulkan_core.h"
        data = (check.KHRONOS[1] + "\nSPDX-License-Identifier: Apache-2.0").encode()
        check.check_credits("vulkan-headers-1", header, data)
        with self.assertRaisesRegex(ValueError, "Vulkan"):
            check.check_credits("vulkan-headers-1", header, data.replace(b"Apache-2.0", b"MIT"))
        with self.assertRaisesRegex(ValueError, "libXISF"):
            check.check_credits("libxisf-1", "libxisf.cpp", b"new copyright")

    @patch.object(check, "qt_inventory", return_value={})
    def test_unlisted_native_binaries(self, _):
        for system, magic in (("macos", b"\xcf\xfa\xed\xfe"), ("linux", b"\x7fELF")):
            (self.root / "unknown").write_bytes(magic)
            with self.assertRaisesRegex(ValueError, "Unexpected"):
                check.check_binaries(self.root, system, self.root, "")

    def test_private_backups_and_secrets(self):
        for path in (".env.local", "src/.ENV.prod", "id_rsa", "id_ed25519", "x/private.ssh",
                     ".aws/credentials", ".netrc", "win\\.Codex\\x", "bp-rp.csv.bak"):
            with self.subTest(path=path), self.assertRaises(ValueError):
                check.privacy(path, b"")
        for secret in (b"-----BEGIN OPENSSH " + b"PRIVATE KEY-----", b"ghp_" + b"x" * 36,
                       b"https://" + b"test:password@example.org"):
            with self.assertRaisesRegex(ValueError, "credential") as error:
                check.privacy("innocent.txt", secret)
            self.assertNotIn(secret.decode(), str(error.exception))
        check.privacy("docs/citations.md", b"Author, title and DOI")

    def test_retired_sequence_is_independent_of_filename(self):
        rows = [(i / 10, 5000 - i) for i in range(60)]
        digest = hashlib.sha256(b"".join(struct.pack("<dd", *p) for p in rows)).hexdigest()
        with patch.object(check, "RETIRED_SEQUENCE", digest):
            for fmt in ("    {%s, %s}, // test\n", "%s,%s\n", "%s  %s\r\n"):
                payload = "".join(fmt % row for row in rows).encode()
                with self.assertRaisesRegex(ValueError, "Retired temperature"):
                    check.privacy("other-name.txt", payload)
                check.privacy("measurements.csv", payload.replace(b"5000", b"5100"))

    def test_public_start_reads_the_root_and_all_refs(self):
        tree = "a" * 40
        identity = b"nitr57 <123+nitr57@users.noreply.github.com> 1000000000 +0100"
        record = (b"tree " + tree.encode() + b"\nauthor " + identity + b"\ncommitter " +
                  identity + b"\n\nInitial public release of Starbench Astro\n")
        develop = b"refs/heads/develop\n"
        origin = b"git@github.com:nitr57/starbench-astro.git\n"
        replies = {"symbolic-ref": develop, "for-each-ref": develop, "rev-parse": b"false\n",
                   "cat-file": record, "status": b"", "remote": b"origin\n"}

        def fake_git(command, *args):
            if command == "remote" and args:
                return replies.get("push", origin) if "--push" in args else origin
            return replies[command]

        with patch.object(check, "git", side_effect=fake_git), \
                patch.object(check, "git_tree", return_value={"example": check.blob_id(b"x")}), \
                patch.object(check, "ROOT", self.root):
            example = self.root / "example"
            example.write_bytes(b"x")
            check.check_public_start(tree)
            for key, bad in [
                    ("symbolic-ref", b"refs/heads/main\n"),
                    ("for-each-ref", b"refs/heads/main\n"),
                    ("for-each-ref", develop + b"refs/tags/old\n"), ("rev-parse", b"true"),
                    ("cat-file", record.replace(b"tree a", b"tree b")),
                    ("cat-file", record.replace(b"\nauthor", b"\nparent abc\nauthor")),
                    ("cat-file", record.replace(b"users.noreply.github.com", b"example.org")),
                    ("cat-file", record + b"private note"), ("status", b" M example"),
                    ("remote", b"origin\nother\n"), ("push", origin.replace(b".git", b"-old"))]:
                with self.subTest(key=key), patch.dict(replies, {key: bad}), \
                        self.assertRaises(ValueError):
                    check.check_public_start(tree)
            example.write_bytes(b"edited")
            with self.assertRaisesRegex(ValueError, "differs"):
                check.check_public_start(tree)

    def test_all_three_locations_point_to_this_run(self):
        project = "owner/project"
        base = f"https://github.com/{project}"
        run = f"{base}/actions/runs/123"
        for tag in ("", "v1.2.3"):
            where = (f"{base}/releases/tag/{tag} or the starbench-sources artifact at {run}"
                     if tag else run)
            text = (f"Source code of this package: {where}\n"
                    f"in starbench-1.2.3-third-party-sources.tar.xz, at {where};\n"
                    f"copies of these archives:\n    {where}")
            check.check_locations(text, project, "123", tag)
            check.check_locations(text, "", "", "")
            extra = f" folder abc of starbench-1.2.3-third-party-sources.tar.xz, at {where}"
            check.check_locations(text + extra, project, "123", tag, {"abc"})
            with self.assertRaisesRegex(ValueError, "attribution"):
                check.check_locations(text + extra + "4", project, "123", tag, {"abc"})
            for i in range(3):
                targets = [run] * 3
                targets[i] += "4"
                wrong = "{}".join(text.split(run)).format(*targets)
                with self.assertRaisesRegex(ValueError, "Wrong source"):
                    check.check_locations(wrong, project, "123", tag)
            if tag:
                with self.assertRaisesRegex(ValueError, "attribution"):
                    wrong = extra.replace("starbench-1.2.3", "starbench-1.2.2")
                    check.check_locations(text + wrong, project, "123", tag, {"abc"})
                with self.assertRaises(ValueError):
                    check.check_locations(text, project, "123", "v2.0.0")

    def test_deployed_qt_libraries_match_licence_and_manifest(self):
        # Exercise the actual install script on synthetic files, including a framework.
        for system, library in (("windows", "Qt6Core.dll"), ("linux", "lib/libQt6Core.so.6"),
                                ("macos", "Starbench.app/Contents/Frameworks/QtCore.framework/"
                                 "Versions/A/QtCore")):
            root = self.root / system
            build = self.root / f"build-{system}"
            qt = root / library
            qt.parent.mkdir(parents=True, exist_ok=True)
            qt.write_bytes(b"test")
            if system == "macos":
                if os.name == "nt":
                    continue
                (qt.parents[2] / "QtCore").symlink_to("Versions/A/QtCore")
            script = self.root / "install.cmake"
            script.write_text('cmake_minimum_required(VERSION 3.24)\n'
                              'include("${FINISH}")\n', encoding="utf-8")
            finish = check.ROOT / "cmake/StarbenchPackageFinish.cmake"
            subprocess.run(["cmake", f"-DFINISH={finish.as_posix()}",
                            f"-DCMAKE_INSTALL_PREFIX={root.as_posix()}",
                            f"-DSTARBENCH_PACKAGE_WORK_DIR={build.as_posix()}/package",
                            "-DSTARBENCH_QT_MODULES=qtbase", "-P", str(script)], check=True)
            text = (check.ROOT / "packaging/qt-sources.sha256").read_text()
            rows = check.check_binaries(root, system, build, text)
            self.assertTrue(any(library in row and "qtbase" in row for row in rows))
            with self.assertRaisesRegex(ValueError, "source reference"):
                check.check_binaries(root, system, build, "")
            extra = root / "plugins/qextra.so"
            extra.parent.mkdir()
            extra.write_bytes(b"test")
            with self.assertRaisesRegex(ValueError, "Unaccounted"):
                check.check_binaries(root, system, build, text)
            extra.unlink()
            qt.write_bytes(b"changed")
            with self.assertRaisesRegex(ValueError, "Changed Qt"):
                check.check_binaries(root, system, build, text)

    def test_german_qt_translation_is_accounted_for(self):
        file = self.root / "translations/qtbase_de.qm"
        core = self.root / "lib/libQt6Core.so.6"
        for path in (file, core):
            path.parent.mkdir()
            path.write_bytes(b"test")
        (self.root / "package").mkdir()
        (self.root / "package/qt-files.txt").write_text("".join(
            f"{module}|{check.sha256(path)}|{path.relative_to(self.root).as_posix()}\n"
            for module, path in (("qttranslations", file), ("qtbase", core))))
        (self.root / "packaging").mkdir()
        (self.root / "packaging/qt-sources.sha256").write_text(
            f"{'0' * 64}  qtbase-everywhere-src-1.tar.xz\n"
            f"{'0' * 64}  qttranslations-everywhere-src-1.tar.xz\n")
        text = "qtbase-everywhere-src-1.tar.xz and qttranslations-everywhere-src-1.tar.xz"
        with patch.object(check, "ROOT", self.root):
            rows = check.check_binaries(self.root, "linux", self.root, text)
            self.assertTrue(any("qtbase_de.qm" in row and "BSD-3-Clause" in row for row in rows))
            self.assertTrue(any("libQt6Core" in row and "LGPL-3.0" in row for row in rows))
            with self.assertRaisesRegex(ValueError, "source reference: qttranslations"):
                check.check_binaries(self.root, "linux", self.root, text.split()[0])

    def test_windows_uses_system_runtime(self):
        qt = self.root / "Qt6Core.dll"
        qt.write_bytes(b"test")
        for app in ("starbench.exe", "starbench-cli.exe"):
            (self.root / app).write_bytes(b"test")
        files = {qt: "qtbase"}
        with patch.object(check, "qt_inventory", return_value=files):
            check.check_binaries(self.root, "windows", self.root, "")
            for name in ("MSVCP140.dll", "platforms/vcruntime140_1.DLL", "concrt140.dll",
                         "vc_redist.x64.EXE", "redist/vc_runtimeMinimum_x64.msi"):
                with self.subTest(name=name):
                    extra = self.root / name
                    extra.parent.mkdir(exist_ok=True)
                    extra.write_bytes(b"test")
                    if name.startswith("platforms/"):
                        files[extra] = "qtbase"
                    with self.assertRaisesRegex(ValueError, "Unexpected Windows"):
                        check.check_binaries(self.root, "windows", self.root, "")
                    extra.unlink()

            (self.root / "other.dat").write_bytes(b"MZhidden")
            with self.assertRaisesRegex(ValueError, "Unexpected Windows"):
                check.check_binaries(self.root, "windows", self.root, "")

    @patch.object(check, "qt_inventory", return_value={})
    def test_icu_licence_and_links(self, _):
        lib = self.root / "lib/libicui18n.so.73.2"
        lib.parent.mkdir()
        lib.write_bytes(b"test")
        terms = self.root / "licenses/ICU-LICENSE.txt"
        terms.parent.mkdir()
        terms.write_bytes((check.LICENCES / "ICU-73.2.txt").read_bytes())
        text = f"ICU 73.2 (Unicode) {lib.name} licenses/ICU-LICENSE.txt"
        self.assertEqual(len(check.check_binaries(self.root, "linux", self.root, text)), 1)
        terms.write_bytes(b"truncated")
        with self.assertRaisesRegex(ValueError, "ICU"):
            check.check_binaries(self.root, "linux", self.root, text)
        if os.name != "nt":
            (self.root / "broken").symlink_to("missing")
            with self.assertRaisesRegex(ValueError, "Broken"):
                check.check_binaries(self.root, "linux", self.root, text)

    def test_notices(self):
        for source, target in (("LICENSE", "LICENSE.txt"), ("AUTHORS", "AUTHORS.txt")):
            (self.root / target).write_bytes((check.ROOT / source).read_bytes())
        for file in ("CC-BY-4.0.txt", "CC-BY-SA-4.0.txt", "CC-BY-NC-SA-4.0.txt",
                     "reference-spectra.txt",
                     "LGPL-3.0.txt", "qt/THIRD-PARTY-CODE-IN-QT.txt"):
            path = self.root / "licenses" / file
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes((check.LICENCES / file).read_bytes())
        text = ("Copyright (C) The Qt Company Ltd. LGPL-3.0 licenses/LGPL-3.0.txt "
                "the work of the Independent JPEG Group, The FreeType Project "
                "reverse engineer the program to debug changes to Qt "
                "LICENSE.txt CC-BY-SA-4.0 10.25039/CIE.DS.etgmuqt5 10.25039/CIE.DS.hjfjmt59 "
                "10.17909/t9-khb7-4049 M. Montalto user-supplied local table "
                "https://arxiv.org/abs/2302.03700v2 CC-BY-4.0 "
                "10.26093/cds/aladin/3a4t-avb https://www1.phys.vt.edu/~halpha/ack.html "
                "CC BY-NC 3.0 IGO OpenNGC https://opendatacommons.org/licenses/odbl/1-0/ "
                "E. E. Mamajek /actions/runs/1 qtbase-everywhere-src-1")
        text += f" {check.XISF_CREDIT} {' '.join(check.KHRONOS)} Apache-2.0 for the C headers "
        text += (check.ROOT / "app/fonts/LICENSE.txt").read_text(encoding="utf-8")
        text += (check.ROOT / "data/curves/siril-spcc-database/README.md").read_text(
            encoding="utf-8")
        text += (check.LICENCES / "CC-BY-NC-SA-4.0.txt").read_text(encoding="utf-8")
        for library in check.LIBRARIES | check.GPU | {"noto-serif"}:
            for path in (check.LICENCES / library).rglob("*"):
                if path.is_file():
                    text += path.read_text(encoding="utf-8")
        notices = self.root / "THIRD-PARTY-NOTICES.txt"
        notices.write_text(text, encoding="utf-8")
        check.check_notices(self.root, "linux", set())
        notices.write_text(text.replace("Apache-2.0 for the C headers", "MIT"), encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "attribution"):
            check.check_notices(self.root, "linux", set())
        # Qt's German translation brings its own licence text.
        german = text + " qttranslations-everywhere-src-1 licenses/qt/BSD-3-Clause.txt"
        notices.write_text(german, encoding="utf-8")
        licence = self.root / "licenses/qt/BSD-3-Clause.txt"
        licence.write_text("another text", encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "Wrong qt/BSD-3-Clause"):
            check.check_notices(self.root, "linux", set())
        licence.write_bytes((check.LICENCES / "qt/BSD-3-Clause.txt").read_bytes())
        check.check_notices(self.root, "linux", set())
        notices.write_text(text, encoding="utf-8")
        guide = self.root / "README-WINDOWS.txt"
        guide.write_bytes((check.ROOT / "packaging" / guide.name).read_bytes())
        # The program for Windows holds Qt's start-up code, which has its own licence text.
        with self.assertRaisesRegex(ValueError, "Wrong qt/QtEntryPoint"):
            check.check_notices(self.root, "windows", set())
        notices.write_text(text + " licenses/qt/QtEntryPoint.txt", encoding="utf-8")
        entry = self.root / "licenses/qt/QtEntryPoint.txt"
        entry.write_text("another text", encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "Wrong qt/QtEntryPoint"):
            check.check_notices(self.root, "windows", set())
        entry.write_bytes((check.LICENCES / "qt/QtEntryPoint.txt").read_bytes())
        check.check_notices(self.root, "windows", set())
        guide.write_text("obsolete")
        with self.assertRaisesRegex(ValueError, "Wrong README-WINDOWS"):
            check.check_notices(self.root, "windows", set())
        notices.write_text(text.replace("Rochester Institute of Technology", ""), encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "attribution"):
            check.check_notices(self.root, "linux", set())
        notices.write_text(text.replace("10.25039/CIE.DS.etgmuqt5", ""), encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "attribution"):
            check.check_notices(self.root, "linux", set())
        (self.root / "licenses/CC-BY-SA-4.0.txt").write_text("wrong")
        with self.assertRaisesRegex(ValueError, "Wrong CC-BY-SA"):
            check.check_notices(self.root, "linux", set())

    def test_appimage_only_accepts_the_checkout_runtime_sources(self):
        recipe = self.root / "packaging/appimage"
        sources = self.root / "runtime-sources"
        licences = self.root / "licenses/appimage"
        for folder in (recipe, sources, licences):
            folder.mkdir(parents=True)
        archive = sources / "library.tar.gz"
        archive.write_bytes(b"pinned")
        for folder in (recipe, sources):
            (folder / "sources.sha256").write_text(f"{check.sha256(archive)}  {archive.name}\n")
            (folder / "build-runtime.sh").write_bytes(b"recipe")
        for folder in (recipe, self.root):
            (folder / "AppRun").write_bytes(b"launcher")
        (recipe / "README.txt").write_bytes(b"guide")
        (self.root / "README-AppImage.txt").write_bytes(b"guide")
        for name in ("runtime.txt", "squashfuse.txt", "libfuse.txt", "LGPL-2.1.txt"):
            (licences / name).write_bytes(b"terms")
        with patch.object(check, "ROOT", self.root):
            self.assertEqual(check.check_appimage(self.root), {archive})
            extra = sources / "another.tar.gz"
            extra.write_bytes(b"unexpected")
            with self.assertRaisesRegex(ValueError, "Unexpected launcher"):
                check.check_appimage(self.root)
            extra.unlink()
            archive.write_bytes(b"changed")
            (sources / "sources.sha256").write_text(f"{check.sha256(archive)}  {archive.name}\n")
            with self.assertRaisesRegex(ValueError, "Wrong checksum"):
                check.check_appimage(self.root)

    @patch.object(check, "git_tree", return_value={})
    def test_release_matches_all_tested_files(self, _):
        with patch.object(check, "ROOT", self.root):
            pin = self.root / "packaging/qt-sources.sha256"
            pin.parent.mkdir()
            files = self.root / "files"
            files.mkdir()
            qt = files / "qt.tar.xz"
            qt.write_bytes(b"qt")
            pin.write_text(f"{check.sha256(qt)}  {qt.name}\n")
            with tarfile.open(files / "starbench-source.tar.gz", "w:gz"):
                pass
            (files / "starbench-1.0.0-third-party-sources.tar.xz").write_bytes(b"lib")
            sums = files / "SOURCE-SHA256SUMS"
            sums.write_text("".join(f"{check.sha256(p)}  {p.name}\n" for p in files.iterdir()))
            for platform, suffix in check.PACKAGES.items():
                package = files / ("starbench-1.0.0-" + suffix)
                package.write_bytes(platform.encode())
                check.record_test(package, files, "linux" if platform == "appimage" else platform)
            check.check_release(files, "v1.0.0")
            with self.assertRaises(ValueError):
                check.check_release(files, "v1.0.1")
            original = sums.read_bytes()
            sums.write_bytes(original + b"\n")
            with self.assertRaisesRegex(ValueError, "checksum"):
                check.check_release(files, "v1.0.0")
            sums.write_bytes(original)
            package.write_bytes(b"untested")
            with self.assertRaisesRegex(ValueError, "checksum"):
                check.check_release(files, "v1.0.0")

    def test_check_downloads_against_tag_and_reviewed_draft(self):
        tag = "v1.2.3"
        prefix = "starbench-1.2.3-"
        run = "1234"
        repo = "https://github.com/" + release.REPOSITORY
        where = f"{repo}/releases/tag/{tag} or the starbench-sources artifact at "
        where += f"{repo}/actions/runs/{run}"
        files = self.root / "downloads"
        files.mkdir()
        qt = files / "qtbase-everywhere-src-1.tar.xz"
        qt.write_bytes(b"qt")
        pin = self.root / "packaging/qt-sources.sha256"
        pin.parent.mkdir()
        pin.write_text(f"{check.sha256(qt)}  {qt.name}\n")
        third = prefix + "third-party-sources"
        folders = [name + "-1" for name in sorted(check.LIBRARIES | check.GPU)]
        readme = "".join(f"{name}/\n" for name in folders)
        text = f"Source code of this package: {where}\ncopies of these archives: {where}\n"
        text += f"{qt.name}\n"
        for folder in folders + ["libxisf-1/lz4", "libxisf-1/pugixml"]:
            text += f"folder {folder} of {third}.tar.xz, at {where}\n"

        def archive(name, path, body):
            data = body.encode()
            with tarfile.open(files / name, "w:xz" if name.endswith(".xz") else "w:gz") as tar:
                info = tarfile.TarInfo(path)
                info.size = len(data)
                tar.addfile(info, io.BytesIO(data))

        archive("starbench-source.tar.gz", "README.md", "project")
        archive(third + ".tar.xz", third + "/README.txt", readme)
        linux = prefix + check.PACKAGES["linux"]
        archive(linux, linux[:-7] + "/" + release.NOTICE, text)
        image = files / (prefix + check.PACKAGES["appimage"])
        header = b"\x7fELF\x02\x01\x01\x00AI\x02" + bytes(7) + b"\x3e\x00"
        image.write_bytes(header)
        windows = prefix + check.PACKAGES["windows"]
        with zipfile.ZipFile(files / windows, "w") as package:
            package.writestr(windows[:-4] + "/" + release.NOTICE, text)
        (files / (prefix + check.PACKAGES["macos"])).write_bytes(b"image")
        volume = self.root / "mounted"
        bundle = volume / "Starbench.app/Contents/Resources"
        bundle.mkdir(parents=True)
        for folder in (bundle, volume):
            (folder / release.NOTICE).write_text(text)
        sums = files / "SHA256SUMS"
        sums.write_text("".join(f"{check.sha256(p)}  {p.name}\n" for p in files.iterdir()))
        saved = self.root / "reviewed"
        saved.write_bytes(sums.read_bytes())
        tree = {"README.md": check.blob_id(b"project")}
        with patch.object(check, "ROOT", self.root), patch.object(check, "git_tree",
                return_value=tree), patch.object(check, "git", return_value=b"commit"):
            release.verify(files, tag, run, volume, trusted_sums=saved)
            release.verify(files, tag, run)
            image.write_bytes(header.replace(b"AI\x02", b"AI\x01"))
            sums.write_text(sums.read_text().replace(hashlib.sha256(header).hexdigest(),
                                                     check.sha256(image)))
            with self.assertRaisesRegex(ValueError, "Type 2 AppImage"):
                release.verify(files, tag, run)
            image.write_bytes(header)
            sums.write_bytes(saved.read_bytes())
            with patch.object(check, "git", side_effect=[b"checkout", b"wrong"]):
                with self.assertRaisesRegex(ValueError, "tag"):
                    release.verify(files, tag, run)
            with self.assertRaisesRegex(ValueError, "source location"):
                release.verify(files, tag, run + "5")
            (bundle / release.NOTICE).write_text("wrong")
            with self.assertRaisesRegex(ValueError, "macOS"):
                release.verify(files, tag, run, volume)
            saved.write_bytes(b"different")
            with self.assertRaisesRegex(ValueError, "draft"):
                release.verify(files, tag, run, trusted_sums=saved)
            (files / linux).write_bytes(b"changed")
            with self.assertRaisesRegex(ValueError, "checksum"):
                release.verify(files, tag, run)

    def test_public_download_uses_only_the_named_release(self):
        with patch.object(release.subprocess, "run") as invoke:
            directory = self.root / "new"
            with self.assertRaisesRegex(ValueError, "asset name"):
                release.fetch(directory, "v1.2.3", {"../unexpected"})
            release.fetch(directory, "v1.2.3", {"SHA256SUMS"})
            args = invoke.call_args.args[0]
            self.assertIn("https://github.com/nitr57/starbench-astro/releases/download/"
                          "v1.2.3/SHA256SUMS", args)
            self.assertEqual(args[1], "--disable")
            self.assertIn("=https", args)
            with self.assertRaises(FileExistsError):
                release.fetch(directory, "v1.2.3", {"SHA256SUMS"})
            invoke.assert_called_once()

    def test_source_checksums(self):
        sums = self.root / "sums"
        payload = self.root / "source.tar.xz"
        payload.write_bytes(b"archive")
        sums.write_text(f"{hashlib.sha256(payload.read_bytes()).hexdigest()}  {payload.name}\n")
        self.assertEqual(check.check_sums(self.root, sums), {payload.name})
        payload.write_bytes(b"partial")
        with self.assertRaisesRegex(ValueError, "Wrong checksum"):
            check.check_sums(self.root, sums)


if __name__ == "__main__":
    unittest.main()
