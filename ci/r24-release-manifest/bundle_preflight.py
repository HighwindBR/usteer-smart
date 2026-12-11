#!/usr/bin/env python3
"""Offline signed bundle preflight; never installs or authorizes deployment."""
import argparse
import json
import os
from pathlib import Path
import shutil
import stat
import subprocess
import tempfile

from verify_manifest import ORIGINALS, read, require, verify, digest


def apk_call(apk, *args, cwd=None):
    result = subprocess.run([str(apk), *map(str, args)], cwd=cwd, capture_output=True, timeout=60)
    require(result.returncode == 0, "SDK APK verification or extraction failed")
    return result.stdout


def normalized_control_dump(raw):
    """Keep every SDK dump line except explicit signature annotations.

    Unknown output changes fail closed, not a reason to drop more fields.
    Only pinned originals may be dumped without trust; signed input must
    already pass strict SDK verify. Compare using the same pinned SDK.
    """
    lines = raw.splitlines(keepends=True)
    require(bool(lines), "empty SDK metadata dump")
    kept = [line for line in lines if not line.startswith(b"# sig ")]
    require(any(line.startswith(b"scripts:") for line in kept),
            "SDK metadata dump lacks package scripts")
    require(any(line.startswith(b"paths:") for line in kept),
            "SDK metadata dump lacks package file metadata")
    return b"".join(kept)


def check_control_equivalence(before, after):
    require(normalized_control_dump(before) == normalized_control_dump(after),
            "signed APK control metadata differs")


def payload(root):
    result = {}
    for path in sorted(root.rglob("*")):
        relative = str(path.relative_to(root))
        info = path.lstat()
        mode = stat.S_IMODE(info.st_mode)
        if stat.S_ISLNK(info.st_mode):
            value = ("symlink", mode, os.readlink(path))
        elif stat.S_ISDIR(info.st_mode):
            value = ("directory", mode)
        elif stat.S_ISREG(info.st_mode):
            value = ("file", mode, digest(read(path, 16*1024*1024))) if info.st_size else ("file", mode, digest(b""))
        else:
            raise ValueError("unsupported extracted file type")
        result[relative] = value
    require(bool(result), "empty extracted payload")
    return result


def check(bundle, fingerprint, apk):
    require(os.geteuid() != 0, "run offline checker as unprivileged user")
    require(apk.is_absolute() and apk.is_file() and os.access(apk, os.X_OK), "trusted SDK APK executable required")
    for d in (bundle, bundle / "original", bundle / "signed"):
        require(d.is_dir() and not d.is_symlink(), "invalid input directory")
    # Snapshot into a private directory. Subsequent checks use these exact
    # bytes, never reopen user inputs. Not an installer or concurrent-writer lock.
    with tempfile.TemporaryDirectory(prefix="r24-bundle-preflight-") as temp:
        root = Path(temp)
        snap = root / "bundle"
        snap.mkdir()
        for d in ("original", "signed"):
            (snap / d).mkdir()
        for name in ("manifest.json", "manifest.sig", "public.pem"):
            (snap / name).write_bytes(read(bundle / name, 16384))
        for name in ORIGINALS:
            for d in ("original", "signed"):
                (snap / d / name).write_bytes(read(bundle / d / name, 16*1024*1024))
        result = verify(snap, fingerprint)
        keys = root / "keys"
        keys.mkdir()
        shutil.copyfile(snap / "public.pem", keys / "release-public.pem")
        packages = {}
        for i, name in enumerate(ORIGINALS):
            original, signed = snap / "original" / name, snap / "signed" / name
            apk_call(apk, "--keys-dir", keys, "--no-network", "verify", signed)
            before, after = root / f"before-{i}", root / f"after-{i}"
            before.mkdir()
            after.mkdir()
            # Only pinned original bytes are extracted with the unsigned
            # override. Never used for signed verification or installation.
            apk_call(apk, "--no-network", "--allow-untrusted", "extract", original, cwd=before)
            apk_call(apk, "--no-network", "--keys-dir", keys, "extract", signed, cwd=after)
            require(payload(before) == payload(after), "signed payload or modes differ")
            original_meta = apk_call(apk, "--no-network", "--allow-untrusted", "adbdump", original)
            signed_meta = apk_call(apk, "--no-network", "--keys-dir", keys, "adbdump", signed)
            check_control_equivalence(original_meta, signed_meta)
            packages[name] = {"sdk_signature": "PASS", "extracted_payload_modes": "PASS",
                              "sdk_control_dump_equivalence": "PASS"}
        result.update({"bundle_preflight": "PASS", "packages": packages,
                       "apk_signature_payload_equivalence": "PASS_SDK_ONLY",
                       "scope": "offline_snapshot_manifest_sdk_signature_payload_modes_control_dump"})
        return result


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("bundle", type=Path)
    p.add_argument("--expected-fingerprint", required=True)
    p.add_argument("--sdk-apk", type=Path, required=True)
    a = p.parse_args()
    try:
        report = check(a.bundle, a.expected_fingerprint, a.sdk_apk)
    except (OSError, ValueError, TypeError, subprocess.SubprocessError) as e:
        report = {"bundle_preflight": "FAIL", "reason": str(e)[:300],
                  "release_status": "BLOCKED", "installation_authorized": False,
                  "physical_router_accessed": False}
        print(json.dumps(report, sort_keys=True))
        return 1
    print(json.dumps(report, sort_keys=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
