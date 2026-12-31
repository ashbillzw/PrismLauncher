"""Windows offline regressions. All writes go to an isolated temporary tree."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
from unittest.mock import patch
from zipfile import ZipFile

from register_launcher import EXE, register_launcher
from register_pack import INDEX, MARKER, encode, file_hash, read_json, register

SCRIPT = Path(__file__).resolve().parents[2] / "launcher/resources/niijima/update.ps1"


class Releases(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name) / "新岛 test"
        self.root.mkdir()
        self.packs = self.root / "packs"
        self.packs.mkdir()
        self.index = self.packs / "latest.json"
        self.runtime = self.root / "runtime"
        self.runtime.mkdir()
        (self.runtime / EXE).write_bytes(b"program")
        (self.runtime / "accounts.json").write_bytes(b"private")
        self.version = self.root / "version.json"
        self.version.write_bytes(encode({"id": "5", "version": "1.0"}))
        self.registry = self.root / "registry.json"

    def pack(self, label, channel):
        source = self.root / "source.zip"
        with ZipFile(source, "w") as archive:
            archive.writestr(INDEX, encode({"versionId": label}))
            archive.writestr(MARKER, b"{}")
        register(source, self.packs, self.registry, channel)

    def launcher(self):
        register_launcher(self.runtime, self.packs, self.registry, version_file=self.version)

    def test_default_registry_is_shared_outside_checkout(self):
        # Use a fresh interpreter so both module defaults see the isolated home.
        script = """
from pathlib import Path
from register_pack import DEFAULT_REGISTRY, register
from register_launcher import register_launcher
from inspect import signature
expected = Path.home() / '.niijima/releases/latest.json'
assert DEFAULT_REGISTRY == expected
for writer in (register, register_launcher):
    assert signature(writer).parameters['registry'].default == expected
"""
        subprocess.run([sys.executable, "-B", "-c", script], cwd=Path(__file__).parent,
                       env={**os.environ, "USERPROFILE": str(self.root)}, check=True)

    def test_independent_publication(self):
        legacy = {"4": {"file": "old.zip", "version": "old", "notes": 1}}
        self.registry.write_bytes(encode(legacy))
        self.index.write_bytes(encode({"channels": {"master": legacy, "ashbill": legacy},
                                       "cdks": {"personal": "ashbill", "other": "private"}, "custom": [2]}))
        self.launcher()
        self.pack("1.2.a", "admin")
        self.pack("1.2", "master")
        self.pack("1.2", "master")
        self.launcher()
        data = read_json(self.index.read_bytes())
        self.assertEqual(data["channels"]["ashbill"], legacy)
        self.assertEqual(data["channels"]["master"]["4"], legacy["4"])
        self.assertEqual(data["cdks"], {"personal": "admin", "other": "private"})
        self.assertEqual(data["custom"], [2])
        self.assertEqual(list(data["channels"]["master"]), ["4", "5"])
        self.assertEqual(list(data["channels"]["admin"]), ["1"])
        self.assertEqual(list(data["launcher"]["update"]), ["5"])
        for record in [data["channels"]["master"]["5"], data["channels"]["admin"]["1"], data["launcher"]["update"]["5"]]:
            self.assertEqual(record["sha256"], file_hash(self.packs / record["file"]))
        self.assertEqual(data["channels"]["admin"]["1"]["file"], "新岛铁道 v1.2.a.zip")
        self.assertEqual(data["launcher"]["update"]["5"]["file"], "新岛启动器 v1.0-r5.zip")
        with ZipFile(self.packs / data["launcher"]["update"]["5"]["file"]) as archive:
            self.assertEqual(archive.namelist(), [EXE])
        with ZipFile(self.packs / data["channels"]["admin"]["1"]["file"]) as archive:
            self.assertEqual(read_json(archive.read(MARKER)), {"channel": "admin", "pack-id": "1"})
        self.assertNotIn("custom", read_json(self.registry.read_bytes()))
        (self.runtime / EXE).write_bytes(b"different")
        with self.assertRaises(ValueError):
            self.launcher()
        self.assertEqual(read_json(self.index.read_bytes()), data)

    def test_prior_names_and_downloads_survive_retry(self):
        self.registry = self.index
        self.pack("1.6.a", "admin")
        self.launcher()
        data = read_json(self.index.read_bytes())
        for entry, name in [(data["channels"]["admin"]["1"], "admin-新岛铁道 v1.6.a.zip"),
                            (data["launcher"]["update"]["5"], "launcher-5.zip")]:
            (self.packs / entry["file"]).rename(self.packs / name)
            entry["file"] = name
        data["channels"]["pcl"] = {"42": {"file": "prior.zip"}}
        data["launcher"]["installer"] = {"5": {"file": "launcher.exe"}}
        data["pcl2"] = {"installer": {"2": {"file": "wizard.exe"}}}
        self.index.write_bytes(encode(data))
        self.pack("1.6.a", "admin")
        self.launcher()
        self.assertEqual(read_json(self.index.read_bytes()), data)

    def test_download_formats_are_not_launcher_packs(self):
        source = self.root / "index.zip"
        with ZipFile(source, "w") as archive:
            archive.writestr(INDEX, encode({"versionId": "1.6.a", "files": [{"path": "mod.jar"}]}))
            archive.writestr(MARKER, b"{}")
        for channel in ("master", "admin", "pcl", "fcl", "modrinth"):
            with self.assertRaises(ValueError):
                register(source, self.packs, self.registry, channel)
        self.assertFalse(self.index.exists())

    def test_reject_conflicting_digest_before_publishing(self):
        self.registry.write_bytes(encode({"launcher": {"update": {"5": {"version": "1.0", "file": "launcher-5.zip", "sha256": "0" * 64}}}}))
        with self.assertRaisesRegex(ValueError, "checksum"):
            self.launcher()
        self.assertFalse(self.index.exists())
        self.assertFalse((self.packs / "launcher-5.zip").exists())

    def test_disabled(self):
        (self.packs / "niijima-release.json").write_bytes(encode({"verifyDownloads": False}))
        self.registry = self.index
        with patch("register_pack.file_hash", side_effect=AssertionError):
            self.pack("1.0", "master")
            self.launcher()
        self.assertNotIn("sha256", self.index.read_text(encoding="utf8"))

    def test_update_helper(self):
        # The fixture acknowledges startup or exits before doing so. No launcher or game is opened.
        src = self.root / "probe.cs"
        src.write_text(r"""
using System;
using System.IO;
using System.Threading;
class Probe {
    static void Main(string[] args) {
        var state = Environment.GetEnvironmentVariable("NIIJIMA_UPDATE_STATE");
        if (state == "rollback") {
            File.WriteAllText(Path.Combine(args[1], "restored"), "yes");
        } else if (File.Exists("accept.dll")) {
            File.WriteAllText(Path.Combine(state, "ready"), "5");
            Thread.Sleep(650);
        }
    }
}
""")
        csc = Path(os.environ["SystemRoot"]) / "Microsoft.NET/Framework64/v4.0.30319/csc.exe"
        probe = self.root / "probe.exe"
        subprocess.run([csc, "/nologo", "/target:winexe", f"/out:{probe}", src], check=True)
        for case in ("success", "crash", "partial", "traversal", "checksum"):
            with self.subTest(case=case):
                self.run_helper(case, probe)

    def run_helper(self, case, probe):
        root = self.root / case
        work = root / ".niijima-update-A1b2c3"
        work.mkdir(parents=True)
        (root / "logs").mkdir()
        script = work / SCRIPT.name
        shutil.copyfile(SCRIPT, script)
        shutil.copyfile(probe, root / EXE)
        (root / "library.dll").write_bytes(b"before")
        (root / "accounts.json").write_bytes(b"preserve")
        if case == "partial":
            (root / "blocked.dll").mkdir()
        archive = root / "new.zip"
        with ZipFile(archive, "w") as z:
            z.writestr("library.dll", b"after")
            z.writestr("added.dll", b"added")
            z.write(probe, EXE)
            if case == "success":
                z.writestr("accept.dll", b"yes")
            if case == "partial":
                z.writestr("blocked.dll", b"bad")
            if case == "traversal":
                z.writestr("../accounts.json", b"bad")
        digest = file_hash(archive) if case != "checksum" else "0" * 64
        with subprocess.Popen([sys.executable, "-c", "input()"], stdin=subprocess.PIPE) as parent:
            cmd = ["powershell.exe", "-NoProfile", "-NonInteractive", "-WindowStyle", "Hidden",
                   "-ExecutionPolicy", "RemoteSigned", "-File", script, "-ParentId", str(parent.pid),
                   "-Archive", archive, "-DataDir", root, "-Version", "5", "-Digest", digest]
            with subprocess.Popen(cmd, cwd=root) as helper:
                for _ in range(200):
                    if (work / "prepared").exists() or helper.poll() is not None:
                        break
                    time.sleep(.05)
                (work / "apply").touch()
                parent.communicate(b"\n", timeout=5)
                code = helper.wait(timeout=15)
        log = (root / "logs/niijima-update.log").read_text(encoding="utf8")
        self.assertEqual((root / "accounts.json").read_bytes(), b"preserve")
        self.assertEqual((root / "library.dll").read_bytes(), b"after" if case == "success" else b"before", log)
        self.assertEqual((root / "added.dll").exists(), case == "success", log)
        if case in ("traversal", "checksum"):
            self.assertNotEqual(code, 0, log)
            self.assertFalse((work / "prepared").exists(), log)
        else:
            self.assertEqual(code, 0, log)
            self.assertFalse(work.exists(), log)
            if case != "success":
                for _ in range(100):
                    if (root / "restored").exists():
                        break
                    time.sleep(.05)
                self.assertTrue((root / "restored").exists(), log)


if __name__ == "__main__":
    unittest.main()
