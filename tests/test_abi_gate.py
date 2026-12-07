#!/usr/bin/env python3
"""Offline negative fixtures for AArch64 ELF/APK dependency gate."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

TOOL = Path(__file__).resolve().parents[1] / "tools/w6x/rc2-abi-gate.py"
DEPS = ("libblobmsg-json20260213", "libc", "libjson-c5", "libnl-tiny1",
        "libubox20260213", "libubus20251202")
LIBS = ("libblobmsg_json.so.20260213", "libc.so", "libgcc_s.so.1",
        "libjson-c.so.5", "libnl-tiny.so.1", "libubox.so.20260213",
        "libubus.so.20251202")


class AbiChecks(unittest.TestCase):
    def setUp(self):
        t = tempfile.TemporaryDirectory()
        self.addCleanup(t.cleanup)
        self.folder = Path(t.name)
        (self.folder / "base-feed-commit.txt").write_text(
            "64900e756efa667774214f9c6b17c113222e01f7")
        self.metadata = self.folder / "apk-metadata.txt"
        self.elf = self.folder / "usteerd-elf.txt"
        self.metadata.write_text(
            "info:\n  name: usteer-ng\n  version: 0.2.0-r21\n"
            "  arch: aarch64_cortex-a53\n  depends: # 6 items\n"
            + "".join("    - " + x + "\n" for x in DEPS)
            + "paths:\n      - name: usteerd\n")
        self.elf.write_text(
            "Machine: AArch64\n"
            "[Requesting program interpreter: /lib/ld-musl-aarch64.so.1]\n"
            + "".join(" (NEEDED) Shared library: [" + x + "]\n" for x in LIBS))

    def run_tool(self, mode="capture", success=True):
        r = subprocess.run([sys.executable, str(TOOL), mode, str(self.folder)],
                           text=True, capture_output=True, timeout=8)
        if success:
            self.assertEqual(r.returncode, 0, r.stderr)
        else:
            self.assertNotEqual(r.returncode, 0)
            self.assertIn("FAIL CLOSED:", r.stderr)
        return r

    def test_capture_and_verify(self):
        self.run_tool()
        self.run_tool("verify")
        d = json.loads((self.folder / "RC2-ABI-REPORT.json").read_text())
        self.assertEqual(d["libgcc_indirect"]["expected_package"], "libgcc1")
        self.assertFalse(d["device_libraries_verified"])

    def test_missing_direct_dependency(self):
        self.metadata.write_text(self.metadata.read_text().replace(
            "    - libubus20251202\n", ""))
        self.run_tool(success=False)

    def test_abi_version_drift(self):
        self.elf.write_text(self.elf.read_text().replace(
            "libubox.so.20260213", "libubox.so.20230101"))
        self.run_tool(success=False)

    def test_missing_transitive_soname(self):
        self.elf.write_text(self.elf.read_text().replace(
            " (NEEDED) Shared library: [libgcc_s.so.1]\n", ""))
        self.run_tool(success=False)

    def test_unrecognized_needed(self):
        with self.elf.open("a") as f:
            f.write(" (NEEDED) Shared library: [libsurprise.so]\n")
        self.run_tool(success=False)

    def test_source_pin_mismatch(self):
        (self.folder / "base-feed-commit.txt").write_text("0" * 40)
        self.run_tool(success=False)

    def test_changed_metadata_after_capture(self):
        self.run_tool()
        self.metadata.write_text(self.metadata.read_text() + "# tampered\n")
        self.run_tool("verify", success=False)

    def test_tampered_report(self):
        self.run_tool()
        p = self.folder / "RC2-ABI-REPORT.json"
        doc = json.loads(p.read_text())
        doc["device_libraries_verified"] = True
        p.write_text(json.dumps(doc))
        self.run_tool("verify", success=False)


if __name__ == "__main__":
    unittest.main()
