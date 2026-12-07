#!/usr/bin/env python3
"""Synthetic negative tests for the offline artifact gate; no router access."""
import hashlib
import json
import pathlib
import subprocess
import sys
import tempfile
import unittest

SCRIPT = pathlib.Path(__file__).resolve().parents[1] / "tools/w6x/rc2-artifact-gate.py"
COMMIT = "1" * 40
VERSION = "0.2.0-r21"
APK = "usteer-ng-" + VERSION + ".apk"


def sha(data):
    return hashlib.sha256(data).hexdigest()


class GateTests(unittest.TestCase):
    def setUp(self):
        t = tempfile.TemporaryDirectory()
        self.addCleanup(t.cleanup)
        self.folder = pathlib.Path(t.name)
        for name, value in {
            APK: "synthetic never-install APK",
            "source-commit.txt": COMMIT,
            "build-commit.txt": COMMIT,
            "source-tree.txt": "2" * 40,
            "source.sha256": "3" * 64 + "  source.tar",
            "base-feed-commit.txt": "64900e756efa667774214f9c6b17c113222e01f7",
            "packages-feed-commit.txt": "Packages feed: 093d551675b1119a06ef224d419905e8d6b2af1a",
            "feeds.buildinfo": "test fixtures, not real feed pins",
            "feeds.conf": "test fixture feeds",
            "usteerd-elf.txt": "Machine: AArch64\ninterpreter ld-musl-aarch64.so.1",
            "apk-metadata.txt": "name:usteer-ng\nversion:0.2.0-r21",
            "build-environment.txt": "test runner",
            "RC2-ABI-REPORT.json": "synthetic gate report",
        }.items():
            (self.folder / name).write_text(value)
        (self.folder / "SHA256SUMS").write_text(
            sha((self.folder / APK).read_bytes()) + "  " + APK + "\n")

    def check(self, mode, *extra, accepted=True):
        result = subprocess.run(
            [sys.executable, str(SCRIPT), mode, str(self.folder),
             "--commit", COMMIT, "--version", VERSION, *extra],
            text=True, capture_output=True)
        if accepted:
            self.assertEqual(result.returncode, 0, result.stderr)
        else:
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("FAIL CLOSED:", result.stderr)
        return result

    def test_capture_verify(self):
        self.check("capture")
        result = self.check("verify")
        self.assertIn("BLOCKED:", result.stdout)
        manifest = json.loads((self.folder / "RC2-LAB-MANIFEST.json").read_text())
        self.assertFalse(manifest["trust"]["signed_provenance"])

    def test_sha256sum_standard_relative_prefix(self):
        name = self.folder / "SHA256SUMS"
        line = name.read_text()
        name.write_text(line.replace("  " + APK, "  ./" + APK))
        self.check("capture")
        self.check("verify")

    def test_sha256sum_traversal_rejected(self):
        name = self.folder / "SHA256SUMS"
        line = name.read_text()
        name.write_text(line.replace("  " + APK, "  ../" + APK))
        self.check("capture", accepted=False)

    def test_independent_digest(self):
        self.check("capture")
        self.check("verify", "--external-apk-sha256", sha((self.folder / APK).read_bytes()))
        self.check("verify", "--external-apk-sha256", "0" * 64, accepted=False)

    def test_tampered_apk(self):
        self.check("capture")
        (self.folder / APK).write_bytes(b"changed")
        self.check("verify", accepted=False)

    def test_tampered_metadata(self):
        self.check("capture")
        (self.folder / "feeds.conf").write_text("changed feed")
        self.check("verify", accepted=False)

    def test_tampered_manifest(self):
        self.check("capture")
        name = self.folder / "RC2-LAB-MANIFEST.json"
        manifest = json.loads(name.read_text())
        manifest["trust"]["router_test"] = True
        name.write_text(json.dumps(manifest))
        self.check("verify", accepted=False)

    def test_extra_package_and_missing_package(self):
        (self.folder / "extra.apk").write_bytes(b"x")
        self.check("capture", accepted=False)
        (self.folder / "extra.apk").unlink()
        (self.folder / APK).unlink()
        self.check("capture", accepted=False)

    def test_wrong_source_and_feed(self):
        (self.folder / "source-commit.txt").write_text("0" * 40)
        self.check("capture", accepted=False)
        (self.folder / "source-commit.txt").write_text(COMMIT)
        (self.folder / "base-feed-commit.txt").write_text("0" * 40)
        self.check("capture", accepted=False)

    def test_symlink_is_not_accepted(self):
        path = self.folder / "feeds.conf"
        path.unlink()
        path.symlink_to(self.folder / "feeds.buildinfo")
        self.check("capture", accepted=False)

    def test_no_install_mode(self):
        result = subprocess.run([sys.executable, str(SCRIPT), "install",
                                 str(self.folder)], capture_output=True)
        self.assertNotEqual(result.returncode, 0)


if __name__ == "__main__":
    unittest.main()
