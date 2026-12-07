#!/usr/bin/env python3
"""Separate CLI processes test journal lifecycle, expiry, restart and corruption."""
import json
import hashlib
import hmac
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

TOOL = Path(__file__).resolve().parents[1] / "tools/w6x/rc2-lab-supervisor.py"
SECRET = b"lab-confirmation-secret-kept-in-a-different-file"


class JournalTests(unittest.TestCase):
    def setUp(self):
        t = tempfile.TemporaryDirectory(prefix="rc214-", dir="/tmp")
        self.addCleanup(t.cleanup)
        self.root = Path(t.name)
        self.folder = self.root / "journal"
        self.folder.mkdir(mode=0o700)
        self.secret = self.root / "secret"
        self.secret.write_bytes(SECRET)
        self.secret.chmod(0o600)
        self.seal = self.root / "seal"
        self.seal.write_bytes(b"lab-different-hmac-key-32-bytes-minimum-12345")
        self.seal.chmod(0o600)

    def cli(self, command, *other, expect=10):
        r = subprocess.run([sys.executable, str(TOOL), command,
                            str(self.folder), "--seal-key-file",
                            str(self.seal), *other],
                           capture_output=True, text=True, timeout=7)
        self.assertEqual(r.returncode, expect, r.stdout + r.stderr)
        return r

    def arm(self, ms=1000):
        self.cli("arm", "--timeout-ms", str(ms),
                 "--token-file", str(self.secret))

    def test_independent_confirmation(self):
        self.arm()
        self.cli("check")
        self.cli("confirm", "--token-file", str(self.secret), expect=0)
        self.cli("watch", "--poll-ms", "10", expect=0)
        self.cli("confirm", "--token-file", str(self.secret), expect=0)

    def test_timeout_persists_and_late_confirm_rejected(self):
        self.arm(80)
        self.cli("watch", "--poll-ms", "10", expect=20)
        self.cli("check", expect=20)
        self.cli("confirm", "--token-file", str(self.secret), expect=20)

    def test_watch_process_restarted(self):
        self.arm(150)
        p = subprocess.Popen([sys.executable, str(TOOL), "watch", str(self.folder)],
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        p.kill()
        p.communicate(timeout=3)
        self.cli("watch", "--poll-ms", "10", expect=20)

    def test_wrong_token_does_not_change_state(self):
        self.arm()
        self.secret.write_bytes(b"wrong-token-but-valid-test-length")
        self.cli("confirm", "--token-file", str(self.secret), expect=21)
        self.cli("check")
        self.secret.write_bytes(SECRET)
        self.cli("confirm", "--token-file", str(self.secret), expect=0)

    def test_corrupt_journal_rejected(self):
        self.arm()
        journal = self.folder / "journal.json"
        record = json.loads(journal.read_text())
        record["deadline_ns"] = "tampered"
        journal.write_text(json.dumps(record))
        self.cli("check", expect=21)

    def test_wrong_boot_identity_forces_rollback(self):
        self.arm()
        journal = self.folder / "journal.json"
        record = json.loads(journal.read_text())
        record["boot"] = "00000000-0000-0000-0000-000000000000"
        # Simulate a prior boot with an authentically sealed old record.
        record.pop("mac")
        payload = json.dumps(record, sort_keys=True, separators=(",", ":")).encode()
        record["mac"] = hmac.new(self.seal.read_bytes(), payload, hashlib.sha256).hexdigest()
        journal.write_text(json.dumps(record))
        self.cli("check", expect=20)
        self.cli("check", expect=20)

    def test_forged_confirmation_rejected(self):
        self.arm()
        journal = self.folder / "journal.json"
        record = json.loads(journal.read_text())
        record["state"] = "confirmed"
        journal.write_text(json.dumps(record))
        self.cli("check", expect=21)
        self.cli("confirm", "--token-file", str(self.secret), expect=21)

    def test_forged_deadline_rejected(self):
        self.arm()
        journal = self.folder / "journal.json"
        record = json.loads(journal.read_text())
        record["deadline_ns"] += 600000000
        journal.write_text(json.dumps(record))
        self.cli("check", expect=21)

    def test_wrong_seal_key_rejected(self):
        self.arm()
        self.seal.write_bytes(b"modified-secret-that-is-also-32-bytes-xyz")
        self.cli("check", expect=21)

    def test_symlink_is_denied(self):
        outside = self.root / "outside"
        outside.write_text("{}")
        (self.folder / "journal.json").symlink_to(outside)
        self.cli("check", expect=21)

    def test_no_journal_denied(self):
        self.cli("check", expect=21)

    def test_rearm_denied(self):
        self.arm()
        self.cli("arm", "--timeout-ms", "500", "--token-file",
                 str(self.secret), expect=21)
        self.cli("check")

    def test_nonprivate_token_denied(self):
        self.secret.chmod(0o644)
        self.cli("arm", "--timeout-ms", "500", "--token-file",
                 str(self.secret), expect=21)

    def test_outside_tmp_denied(self):
        r = subprocess.run([sys.executable, str(TOOL), "check", "/etc",
                            "--seal-key-file", str(self.seal)],
                           capture_output=True, text=True)
        self.assertEqual(r.returncode, 21)


if __name__ == "__main__":
    unittest.main()
