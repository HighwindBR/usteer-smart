#!/usr/bin/env python3
"""Synthetic fixtures exercise the verifier, not actual r24 provenance."""
import hashlib
import json
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch
import verify_manifest as v


def run(*args):
    return subprocess.run(["openssl", *map(str, args)], check=True, capture_output=True).stdout


class ManifestTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        root = Path(self.tmp.name)
        self.bundle = root / "bundle"
        self.bundle.mkdir()
        for d in ("original", "signed"):
            (self.bundle / d).mkdir()
        self.private = root / "test-private.pem"
        run("genpkey", "-algorithm", "RSA", "-pkeyopt", "rsa_keygen_bits:2048", "-out", self.private)
        self.key = self.bundle / "public.pem"
        run("pkey", "-in", self.private, "-pubout", "-out", self.key)
        self.fp = hashlib.sha256(run("pkey", "-pubin", "-in", self.key, "-outform", "DER")).hexdigest()
        self.pins = {}
        self.m = {"schema": 1, "commit": v.COMMIT, "tree": v.TREE, "arch": "aarch64_cortex-a53", "packages": {}}
        for name in v.ORIGINALS:
            original = ("synthetic original " + name).encode()
            signed = ("synthetic signed " + name).encode()
            (self.bundle / "original" / name).write_bytes(original)
            (self.bundle / "signed" / name).write_bytes(signed)
            self.pins[name] = v.digest(original)
            self.m["packages"][name] = {"original_sha256": v.digest(original), "signed_sha256": v.digest(signed)}
        patcher = patch.object(v, "ORIGINALS", self.pins)
        patcher.start()
        self.addCleanup(patcher.stop)
        self.sign()

    def sign(self, raw=None):
        m = self.bundle / "manifest.json"
        m.write_bytes(raw if raw is not None else json.dumps(self.m).encode())
        run("dgst", "-sha256", "-sign", self.private, "-out", self.bundle / "manifest.sig", m)

    def test_good_still_blocked(self):
        r = v.verify(self.bundle, self.fp)
        self.assertEqual(r["manifest_identity"], "PASS")
        self.assertEqual(r["release_status"], "BLOCKED")
        self.assertIs(r["installation_authorized"], False)

    def test_wrong_fingerprint(self):
        with self.assertRaises(ValueError):
            v.verify(self.bundle, "0"*64)

    def test_manifest_tamper(self):
        with (self.bundle / "manifest.json").open("ab") as f:
            f.write(b" ")
        with self.assertRaises(subprocess.CalledProcessError):
            v.verify(self.bundle, self.fp)

    def test_duplicate_key_even_when_signed(self):
        raw = json.dumps(self.m).encode()
        self.sign(b'{"schema":1,' + raw[1:])
        with self.assertRaises(ValueError):
            v.verify(self.bundle, self.fp)

    def test_wrong_candidate_even_when_signed(self):
        self.m["commit"] = "0"*40
        self.sign()
        with self.assertRaises(ValueError):
            v.verify(self.bundle, self.fp)

    def test_tampered_rollback(self):
        name = next(iter(self.pins))
        (self.bundle / "signed" / name).write_bytes(b"truncated")
        with self.assertRaises(ValueError):
            v.verify(self.bundle, self.fp)

    def test_unpinned_original_even_when_signed(self):
        name = next(iter(self.pins))
        data = b"substitute"
        (self.bundle / "original" / name).write_bytes(data)
        self.m["packages"][name]["original_sha256"] = v.digest(data)
        self.sign()
        with self.assertRaises(ValueError):
            v.verify(self.bundle, self.fp)

    def test_symlink(self):
        name = next(iter(self.pins))
        path = self.bundle / "signed" / name
        data = path.read_bytes()
        path.unlink()
        target = Path(self.tmp.name) / "outside"
        target.write_bytes(data)
        path.symlink_to(target)
        with self.assertRaises(ValueError):
            v.verify(self.bundle, self.fp)

    def test_extra_authority(self):
        self.m["installation_authorized"] = True
        self.sign()
        with self.assertRaises(ValueError):
            v.verify(self.bundle, self.fp)

    def test_missing_signature(self):
        (self.bundle / "manifest.sig").unlink()
        with self.assertRaises(OSError):
            v.verify(self.bundle, self.fp)


if __name__ == "__main__":
    unittest.main(verbosity=2)
