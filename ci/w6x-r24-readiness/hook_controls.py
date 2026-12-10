#!/usr/bin/env python3
"""Negative safety controls for the genuine r24 package-hooks scratch audit."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
AUDIT = HERE / "audit_package_hooks.py"


class HookControls(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        names = ("W6X_R24_BUNDLE", "W6X_PINNED_FUNCTIONS",
                 "W6X_R24_EXTRACTED")
        if any(not os.environ.get(n) for n in names):
            raise RuntimeError("CI-only fixture paths are mandatory")
        cls.ci90 = Path(os.environ[names[0]])
        cls.pinned = Path(os.environ[names[1]])
        cls.extracted = Path(os.environ[names[2]])

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(prefix="w6x-hook-control-")
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.ci90copy = self.root / "ci90"
        shutil.copytree(self.ci90, self.ci90copy)
        self.basecopy = self.root / "functions.sh"
        shutil.copyfile(self.pinned, self.basecopy)
        self.extractcopy = self.root / "extracted"
        shutil.copytree(self.extracted, self.extractcopy)

    def audit(self):
        return subprocess.run(
            [sys.executable, str(AUDIT), str(self.ci90copy),
             str(self.basecopy), str(self.extractcopy)],
            capture_output=True, text=True, timeout=35, check=False)

    def test_unmodified_pinned_original_controls_pass(self):
        result = self.audit()
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('"status": "PASS_SCRATCH_ONLY"', result.stdout)
        self.assertIn('"release_status": "BLOCKED"', result.stdout)
        self.assertIn('"physical_service_lifecycle_verified": false',
                      result.stdout)

    def test_candidate_hook_drift_fails_closed(self):
        p = self.ci90copy / "apk-metadata.txt"
        p.write_text(p.read_text().replace("default_prerm", "unsafe_new_code", 1))
        self.assertEqual(self.audit().returncode, 2)

    def test_pinned_base_semantics_change_fails_closed(self):
        t = self.basecopy.read_text().replace('"$i" start', '"$i" new_action', 1)
        self.basecopy.write_text(t)
        self.assertEqual(self.audit().returncode, 2)

    def test_missing_init_filelist_fails_closed(self):
        p = self.extractcopy / "lib/apk/packages/usteer-ng.list"
        p.write_text("/sbin/usteerd\n")
        result = self.audit()
        self.assertEqual(result.returncode, 2)
        self.assertIn("extracted APK filelist", result.stderr)

    def test_symlinked_binary_fails_closed(self):
        p = self.extractcopy / "sbin/usteerd"
        p.unlink()
        p.symlink_to(self.basecopy)
        self.assertEqual(self.audit().returncode, 2)

    def test_missing_original_reference_fails_closed(self):
        p = self.ci90copy / "rc218-old/usteer-ng-0.0.1-r1.apk"
        p.unlink()
        self.assertEqual(self.audit().returncode, 2)


if __name__ == "__main__":
    unittest.main()
