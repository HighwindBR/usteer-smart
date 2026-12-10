#!/usr/bin/env python3
"""Consolidated offline check, never an installer or release authorization."""
import argparse
import json
import subprocess
from pathlib import Path

import target_readiness as target
from bundle_preflight import check as check_bundle
from verify_manifest import require


def evaluate(artifact, bundle, fingerprint, sdk_apk, inventory=None):
    original = target.audit_artifact(artifact)
    require(original.get("status") == "PASS", "original evidence rejected")
    distribution = check_bundle(bundle, fingerprint, sdk_apk)
    require(distribution.get("bundle_preflight") == "PASS", "signed distribution rejected")
    observed = target.audit_inventory(inventory)
    # The inventory parser verifies schema only. Even matching names and
    # paths do not establish actual runtime ABI or the full solver closure.
    # Do not export private targeted world constraints or raw capture.
    observed = {k: v for k, v in observed.items() if k != "targeted_world_constraints"}
    return {
        "schema": "r24-installer-offline-check-v1",
        "candidate": original,
        "distribution": distribution,
        "target_observations": observed,
        "offline_checks": "PASS",
        "target_closure": "BLOCKED",
        "production_key_custody": "NOT_ESTABLISHED_BY_CHECK",
        "protected_target_staging": "NOT_TESTED",
        "physical_passive_rf": "NOT_TESTED",
        "independent_recovery_access": "NOT_TESTED",
        "release_status": "BLOCKED",
        "installation_authorized": False,
        "physical_router_accessed": False,
        "physical_router_modified": False,
    }


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("artifact", type=Path)
    p.add_argument("bundle", type=Path)
    p.add_argument("--expected-fingerprint", required=True)
    p.add_argument("--sdk-apk", type=Path, required=True)
    p.add_argument("--inventory", type=Path)
    args = p.parse_args()
    try:
        result = evaluate(args.artifact, args.bundle, args.expected_fingerprint, args.sdk_apk, args.inventory)
    except (OSError, ValueError, TypeError, KeyError, subprocess.SubprocessError):
        # Avoid printing arbitrary input-derived fields.
        print(json.dumps({"offline_checks": "FAIL", "release_status": "BLOCKED",
                          "installation_authorized": False, "physical_router_accessed": False,
                          "physical_router_modified": False}))
        return 1
    print(json.dumps(result, sort_keys=True, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
