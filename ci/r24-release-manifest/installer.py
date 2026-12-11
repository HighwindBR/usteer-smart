#!/usr/bin/env python3
"""r24 operator interface, offline only until production gates are established."""
import argparse
import json
import os
from pathlib import Path
import stat
import subprocess

from installer_check import evaluate
from installer_stage import FILES, private_directory, stage
from verify_manifest import digest, read, require, unique_object

BLOCKED = {
    "release_status": "BLOCKED",
    "installation_authorized": False,
    "physical_router_accessed": False,
    "physical_router_modified": False,
}
GATES = {
    "target_closure": "BLOCKED",
    "production_key_custody": "NOT_ESTABLISHED",
    "protected_target_staging": "NOT_PERFORMED",
    "passive_management_effects": "NOT_APPROVED",
    "physical_passive_rf": "NOT_TESTED",
    "independent_recovery_access": "NOT_ESTABLISHED",
    "operator_approval": "NOT_GRANTED",
}


def status(artifact, destination, fingerprint, sdk_apk, inventory=None):
    """Revalidate persistent host bytes; a local receipt alone is not trust."""
    private_directory(destination.parent)
    for d in (destination, destination / "original", destination / "signed"):
        private_directory(d)
    for name in ("host-stage.json", *(relative for relative, _ in FILES)):
        p = destination / name
        info = p.lstat()
        require(stat.S_ISREG(info.st_mode) and info.st_uid == os.geteuid()
                and stat.S_IMODE(info.st_mode) == 0o600 and info.st_nlink == 1,
                "invalid private stage file")
    receipt = json.loads(read(destination / "host-stage.json", 16384),
                         object_pairs_hook=unique_object)
    hashes = {relative: digest(read(destination / relative, limit))
              for relative, limit in FILES}
    expected = {
        "schema": "r24-host-stage-v1", "state": "HOST_STAGED",
        "expected_public_key_fingerprint": fingerprint,
        "files_sha256": hashes, "offline_checks": "PASS",
        "target_staging": "NOT_PERFORMED", "target_closure": "BLOCKED",
        **BLOCKED,
    }
    require(receipt == expected and receipt.get("installation_authorized") is False
            and receipt.get("physical_router_accessed") is False
            and receipt.get("physical_router_modified") is False,
            "invalid host stage receipt")
    checked = evaluate(artifact, destination, fingerprint, sdk_apk, inventory)
    require(checked.get("offline_checks") == "PASS"
            and checked.get("installation_authorized") is False,
            "stage verification not accepted")
    for relative, limit in FILES:
        require(digest(read(destination / relative, limit)) == hashes[relative],
                "staged bytes changed during verification")
    return {**checked, "state": "HOST_STAGED", "host_stage_verified": True,
            "files_sha256": hashes, "gates": GATES, **BLOCKED}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="operation", required=True)
    for name in ("check", "stage", "status"):
        p = sub.add_parser(name)
        p.add_argument("artifact", type=Path)
        p.add_argument("bundle" if name != "status" else "destination", type=Path)
        if name == "stage":
            p.add_argument("destination", type=Path)
        p.add_argument("--expected-fingerprint", required=True)
        p.add_argument("--sdk-apk", type=Path, required=True)
        p.add_argument("--inventory", type=Path)
    for name in ("apply", "confirm", "recover"):
        sub.add_parser(name, help="Unavailable until physical deployment gates are accepted")
    a = parser.parse_args(argv)
    if a.operation in ("apply", "confirm", "recover"):
        print(json.dumps({"operation": a.operation, "state": "BLOCKED",
                          "gates": GATES, **BLOCKED}, sort_keys=True))
        return 3
    try:
        if a.operation == "check":
            result = evaluate(a.artifact, a.bundle, a.expected_fingerprint, a.sdk_apk, a.inventory)
            result = {**result, "state": "OFFLINE_CHECKED"}
        elif a.operation == "stage":
            result = stage(a.artifact, a.bundle, a.expected_fingerprint, a.sdk_apk,
                           a.destination, a.inventory)
        else:
            result = status(a.artifact, a.destination, a.expected_fingerprint, a.sdk_apk, a.inventory)
    except (OSError, ValueError, TypeError, KeyError, subprocess.SubprocessError):
        print(json.dumps({"operation": a.operation, "state": "BLOCKED",
                          "offline_checks": "FAIL", "gates": GATES, **BLOCKED}, sort_keys=True))
        return 1
    print(json.dumps({**result, "operation": a.operation, "gates": GATES, **BLOCKED},
                     sort_keys=True, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
