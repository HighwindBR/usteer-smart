#!/usr/bin/env python3
"""Offline manifest checker. No package install, router access, or authorization."""
import argparse
import hashlib
import json
import re
import stat
import subprocess
import tempfile
from pathlib import Path

COMMIT = "35c9543293e2bd028c979664d9f889d96fbff8b8"
TREE = "58de7a95cef47fbdf462126e2bf5476fa66c1ee8"
ORIGINALS = {
    "usteer-ng-0.0.1-r1.apk": "bfb4a9e64ae769dad1ca0ba934eacc128a860528294e4e5a1b472ea59131549c",
    "usteer-ng-0.2.0-r24.apk": "3888e35fe39da151db6f45066afd9c1175163fb73fd798838cb1bf72aec8cd66",
}
HEX = re.compile(r"[0-9a-f]{64}\Z")


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def read(path, limit):
    require(not path.is_symlink(), "symlink input")
    st = path.stat()
    require(stat.S_ISREG(st.st_mode) and 0 < st.st_size <= limit, "invalid input size/type")
    with path.open("rb") as f:
        data = f.read(limit + 1)
    require(len(data) == st.st_size and len(data) <= limit, "input changed or oversized")
    return data


def digest(data):
    return hashlib.sha256(data).hexdigest()


def unique_object(pairs):
    result = {}
    for k, v in pairs:
        require(k not in result, "duplicate manifest key")
        result[k] = v
    return result


def openssl(*args):
    return subprocess.run(["openssl", *args], check=True, capture_output=True, timeout=20).stdout


def verify(bundle, expected_fingerprint):
    require(HEX.fullmatch(expected_fingerprint), "invalid independent fingerprint")
    for directory in (bundle, bundle / "original", bundle / "signed"):
        require(directory.is_dir() and not directory.is_symlink(), "invalid bundle directory")
    manifest = read(bundle / "manifest.json", 16384)
    signature = read(bundle / "manifest.sig", 16384)
    key = read(bundle / "public.pem", 16384)
    with tempfile.TemporaryDirectory(prefix="r24-manifest-check-") as tmp:
        p = Path(tmp)
        for name, content in (("public.pem", key), ("manifest.json", manifest), ("manifest.sig", signature)):
            (p / name).write_bytes(content)
        der = openssl("pkey", "-pubin", "-in", str(p / "public.pem"), "-outform", "DER")
        require(digest(der) == expected_fingerprint, "public key fingerprint mismatch")
        openssl("dgst", "-sha256", "-verify", str(p / "public.pem"), "-signature",
                str(p / "manifest.sig"), str(p / "manifest.json"))
    m = json.loads(manifest, object_pairs_hook=unique_object)
    require(type(m) is dict and set(m) == {"schema", "commit", "tree", "arch", "packages"}, "manifest schema")
    require(type(m["schema"]) is int and m["schema"] == 1, "schema version")
    require(m["commit"] == COMMIT and m["tree"] == TREE and m["arch"] == "aarch64_cortex-a53", "candidate identity")
    require(type(m["packages"]) is dict and set(m["packages"]) == set(ORIGINALS), "package identity")
    for name, expected in ORIGINALS.items():
        item = m["packages"][name]
        require(type(item) is dict and set(item) == {"original_sha256", "signed_sha256"}, "package fields")
        require(item["original_sha256"] == expected, "original digest not pinned")
        signed_hash = item["signed_sha256"]
        require(isinstance(signed_hash, str) and HEX.fullmatch(signed_hash) and signed_hash != expected, "invalid signed digest")
        require(digest(read(bundle / "original" / name, 16*1024*1024)) == expected, "original bytes mismatch")
        require(digest(read(bundle / "signed" / name, 16*1024*1024)) == signed_hash, "signed bytes mismatch")
    return {"manifest_identity": "PASS", "release_status": "BLOCKED", "installation_authorized": False,
            "scope": "manifest_signature_and_package_bytes_only",
            "apk_signature_payload_equivalence": "SEPARATE_GATE",
            "physical_router_accessed": False}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bundle", type=Path)
    parser.add_argument("--expected-fingerprint", required=True, help="SHA256 DER SPKI, independently obtained")
    args = parser.parse_args()
    try:
        result = verify(args.bundle, args.expected_fingerprint)
    except (OSError, ValueError, TypeError, subprocess.SubprocessError) as exc:
        # Do not disclose package content or arbitrary child output.
        result = {"manifest_identity": "FAIL", "reason": str(exc)[:300],
                  "release_status": "BLOCKED", "installation_authorized": False, "physical_router_accessed": False}
        print(json.dumps(result, sort_keys=True))
        return 1
    print(json.dumps(result, sort_keys=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
