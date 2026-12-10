#!/usr/bin/env python3
"""Prepare a private persistent distribution snapshot on an administration PC.

No target access, package installation, trust-store changes or authorization.
A HOST_STAGED report is not the target STAGED state of INSTALLER-CONTRACT.md.
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import stat
import subprocess

from installer_check import evaluate
from verify_manifest import ORIGINALS, digest, read, require

FILES = [(name, 16384) for name in ("manifest.json", "manifest.sig", "public.pem")]
FILES += [(f"{kind}/{name}", 16 * 1024 * 1024)
          for kind in ("original", "signed") for name in ORIGINALS]


def private_directory(path):
    require(path.is_absolute() and path.resolve() == path, "absolute non-symlink directory required")
    info = path.lstat()
    require(stat.S_ISDIR(info.st_mode) and info.st_uid == os.geteuid()
            and stat.S_IMODE(info.st_mode) == 0o700, "owner-private directory (0700) required")


def write_new(path, data):
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW, 0o600)
    with os.fdopen(fd, "wb") as out:
        out.write(data)
        out.flush()
        os.fsync(out.fileno())


def sync_dir(path):
    fd = os.open(path, os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW)
    try:
        os.fsync(fd)
    finally:
        os.close(fd)


def stage(artifact, bundle, fingerprint, sdk_apk, destination, inventory=None):
    require(os.geteuid() != 0, "run staging as unprivileged user")
    require(destination.is_absolute() and destination.name not in ("", ".", ".."),
            "absolute staging destination required")
    private_directory(destination.parent)
    for source in (bundle, bundle / "original", bundle / "signed"):
        require(source.is_dir() and not source.is_symlink(), "invalid source bundle directory")
    # Exclusive destination creation; an existing or interrupted stage is
    # never overwritten or resumed. The completion record is written last.
    destination.mkdir(mode=0o700)
    try:
        private_directory(destination)
        for kind in ("original", "signed"):
            (destination / kind).mkdir(mode=0o700)
        hashes = {}
        for relative, limit in FILES:
            data = read(bundle / relative, limit)
            write_new(destination / relative, data)
            hashes[relative] = digest(data)
        # The already accepted checker sees the persistent copied bytes,
        # not the original source after a successful check.
        checked = evaluate(artifact, destination, fingerprint, sdk_apk, inventory)
        require(checked.get("offline_checks") == "PASS" and
                checked.get("installation_authorized") is False, "offline check not accepted")
        for relative, limit in FILES:
            require(digest(read(destination / relative, limit)) == hashes[relative],
                    "staged bytes changed during check")
        for kind in ("original", "signed"):
            sync_dir(destination / kind)
        sync_dir(destination)
        report = {"schema": "r24-host-stage-v1", "state": "HOST_STAGED",
                  "expected_public_key_fingerprint": fingerprint,
                  "files_sha256": hashes, "offline_checks": "PASS",
                  "target_staging": "NOT_PERFORMED", "target_closure": "BLOCKED",
                  "release_status": "BLOCKED", "installation_authorized": False,
                  "physical_router_accessed": False, "physical_router_modified": False}
        write_new(destination / "host-stage.json",
                  (json.dumps(report, sort_keys=True, indent=2) + "\n").encode())
        sync_dir(destination)
        sync_dir(destination.parent)
        return report
    except BaseException:
        # Only the directory exclusively created by this call is removed.
        # A hard interruption may leave an incomplete directory: reject it
        # and use a new destination, never infer completion from file presence.
        shutil.rmtree(destination)
        sync_dir(destination.parent)
        raise


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("artifact", type=Path)
    p.add_argument("bundle", type=Path)
    p.add_argument("destination", type=Path)
    p.add_argument("--expected-fingerprint", required=True)
    p.add_argument("--sdk-apk", type=Path, required=True)
    p.add_argument("--inventory", type=Path)
    a = p.parse_args()
    try:
        result = stage(a.artifact, a.bundle, a.expected_fingerprint, a.sdk_apk,
                       a.destination, a.inventory)
    except (OSError, ValueError, TypeError, KeyError, subprocess.SubprocessError):
        print(json.dumps({"state": "BLOCKED", "installation_authorized": False}))
        return 1
    print(json.dumps(result, sort_keys=True, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
