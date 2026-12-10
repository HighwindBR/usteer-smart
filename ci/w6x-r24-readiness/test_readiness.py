#!/usr/bin/env python3
"""Negative/offline tests. They use a copy of CI #90 artifacts, never a router."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest


GATE = Path(__file__).with_name("check.py")
SOURCE = Path(os.environ.get("W6X_R24_BUNDLE", "/nonexistent"))


class OfflineGateTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not SOURCE.is_dir():
            raise RuntimeError("W6X_R24_BUNDLE must point to extracted CI #90 artifact")

    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="w6x-r24-test-")
        self.addCleanup(self.temp.cleanup)
        self.folder = Path(self.temp.name) / "ci90"
        shutil.copytree(SOURCE, self.folder)

    def run_gate(self, *arguments):
        return subprocess.run(
            [sys.executable, str(GATE), str(self.folder), *map(str, arguments)],
            text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            timeout=30, check=False,
        )

    def test_original_artifact_pass_but_deployment_blocked(self):
        result = self.run_gate()
        self.assertEqual(result.returncode, 0, result.stderr)
        document = json.loads(result.stdout)
        self.assertEqual(document["candidate"]["status"], "PASS")
        self.assertEqual(document["release_status"], "BLOCKED")
        self.assertFalse(document["installation_authorized"])
        self.assertFalse(document["candidate"]["target_libraries_verified"])
        self.assertEqual(document["inventory"]["status"], "NOT_PROVIDED")
        self.assertFalse(document["physical_router_accessed"])

    def test_candidate_apk_byte_tamper_fails(self):
        with (self.folder / "usteer-ng-0.2.0-r24.apk").open("ab") as f:
            f.write(b"altered!")
        result = self.run_gate()
        self.assertEqual(result.returncode, 2)
        self.assertIn("FAIL_CLOSED", result.stderr)

    def test_mismatched_tree_fails(self):
        path = self.folder / "RC2-LAB-MANIFEST.json"
        info = json.loads(path.read_text())
        info["source_tree"] = "0" * 40
        path.write_text(json.dumps(info))
        self.assertEqual(self.run_gate().returncode, 2)

    def test_false_claim_of_signature_fails(self):
        path = self.folder / "RC2-LAB-MANIFEST.json"
        info = json.loads(path.read_text())
        info["trust"]["signed_provenance"] = True
        path.write_text(json.dumps(info))
        self.assertEqual(self.run_gate().returncode, 2)

    def test_missing_or_symlinked_evidence_fails(self):
        path = self.folder / "apk-metadata.txt"
        original = path.read_bytes()
        path.unlink()
        path.symlink_to(self.folder / "RC2-ABI-REPORT.json")
        self.assertEqual(self.run_gate().returncode, 2)
        path.unlink()
        path.write_bytes(original)
        (self.folder / "rc218-upgrade.plan").unlink()
        self.assertEqual(self.run_gate().returncode, 2)

    def test_world_constraint_drift_fails(self):
        path = self.folder / "rc218-world-after-downgrade.txt"
        path.write_text(path.read_text() + "unexpected-package\n")
        self.assertEqual(self.run_gate().returncode, 2)

    def test_synthetic_inventory_stays_unattested(self):
        path = Path(self.temp.name) / "fake-inventory.txt"
        path.write_text(
            "W6X_RC217_READONLY_INVENTORY_V1\n"
            "installation_authorized=false\n"
            "DISTRIB_TARGET=mediatek/filogic\n"
            "DISTRIB_ARCH=aarch64_cortex-a53\n"
            "DISTRIB_RELEASE=25.12.6\n"
            "pkg=usteer-ng-0.0.1-r1\n"
            "pkg=libubox20260213-test\n"
            "END_W6X_RC217_INVENTORY\n"
        )
        r = self.run_gate("--inventory", path)
        self.assertEqual(r.returncode, 0, r.stderr)
        doc = json.loads(r.stdout)
        self.assertTrue(doc["inventory"]["claimed_firmware_architecture_match"])
        self.assertFalse(doc["inventory"]["full_target_package_database_captured"])
        self.assertEqual(doc["release_status"], "BLOCKED")
        self.assertFalse(doc["installation_authorized"])

    def test_sensitive_or_malformed_inventory_rejected(self):
        path = Path(self.temp.name) / "fake-inventory.txt"
        path.write_text(
            "W6X_RC217_READONLY_INVENTORY_V1\n"
            "DISTRIB_TARGET=mediatek/filogic\n"
            "SSID=PRIVATE\n"
            "END_W6X_RC217_INVENTORY\n"
        )
        self.assertEqual(self.run_gate("--inventory", path).returncode, 2)

    def test_incomplete_inventory_rejected(self):
        path = Path(self.temp.name) / "fake-inventory.txt"
        path.write_text("W6X_RC217_READONLY_INVENTORY_V1\n")
        self.assertEqual(self.run_gate("--inventory", path).returncode, 2)

    def test_report_cannot_change_artifact(self):
        output = self.folder / "unsafe.json"
        self.assertEqual(self.run_gate("--output", output).returncode, 2)
        self.assertFalse(output.exists())
        good = Path(self.temp.name) / "readiness.json"
        result = self.run_gate("--output", good)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(json.loads(good.read_text())["release_status"], "BLOCKED")


if __name__ == "__main__":
    unittest.main()
