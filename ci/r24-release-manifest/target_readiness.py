#!/usr/bin/env python3
"""Offline, read-only r24 W6x release-readiness evidence gate.

Only reads downloaded CI artifacts and an optional privacy-safe inventory.
Never connects to the router, runs apk, verifies signatures, or authorizes
an installation. All target-specific/release gates stay BLOCKED.
"""
import argparse
import hashlib
import json
import pathlib
import re
import sys

COMMIT = "35c9543293e2bd028c979664d9f889d96fbff8b8"
TREE = "58de7a95cef47fbdf462126e2bf5476fa66c1ee8"
APK = "usteer-ng-0.2.0-r24.apk"
APK_SHA = "3888e35fe39da151db6f45066afd9c1175163fb73fd798838cb1bf72aec8cd66"
OLD_APK = "rc218-old/usteer-ng-0.0.1-r1.apk"
OLD_SHA = "bfb4a9e64ae769dad1ca0ba934eacc128a860528294e4e5a1b472ea59131549c"
DEPS = frozenset({
    "libblobmsg-json20260213", "libc", "libjson-c5",
    "libnl-tiny1", "libubox20260213", "libubus20251202",
})
SONAMES = frozenset({
    "libblobmsg_json.so.20260213", "libc.so", "libgcc_s.so.1",
    "libjson-c.so.5", "libnl-tiny.so.1", "libubox.so.20260213",
    "libubus.so.20251202",
})
BLOCKED = (
    "current_router_inventory_and_firmware",
    "current_router_APK_database_world_reverse_dependencies",
    "actual_target_library_ABI_and_hooks",
    "authentic_rollback_package_and_signature_trust",
    "strict_observe_only_real_hostapd_RF",
    "offline_cloned_actual_target_upgrade_rollback",
    "physical_boot_and_independent_recovery",
    "explicit_installation_authorization",
)


class EvidenceError(ValueError):
    pass


def expect(condition, message):
    if not condition:
        raise EvidenceError(message)


def regular(root, name):
    path = pathlib.PurePosixPath(name)
    expect(not path.is_absolute() and path.parts and
           all(p not in ("", ".", "..") for p in path.parts),
           "invalid evidence path")
    current = root
    for part in path.parts:
        current = current / part
        expect(not current.is_symlink(), "symlink evidence path")
    expect(current.is_file(), "required evidence file missing")
    return current


def read(root, name, *, max_bytes=2_000_000):
    path = regular(root, name)
    expect(path.stat().st_size <= max_bytes, "oversize evidence file")
    return path.read_bytes()


def digest(raw):
    return hashlib.sha256(raw).hexdigest()


def text(root, name):
    return read(root, name).decode("utf-8")


def audit_artifact(root):
    manifest = json.loads(text(root, "RC2-LAB-MANIFEST.json"))
    expect(manifest.get("scope") == "LAB_ONLY_DO_NOT_INSTALL",
           "unrecognized unsigned manifest scope")
    expect(manifest.get("version") == "0.2.0-r24" and
           manifest.get("package") == "usteer-ng" and
           manifest.get("target") == "mediatek/filogic" and
           manifest.get("architecture") == "aarch64_cortex-a53",
           "candidate identity mismatch")
    expect(manifest.get("source_commit") == COMMIT and
           manifest.get("source_tree") == TREE and
           manifest.get("apk") == APK and
           manifest.get("apk_sha256") == APK_SHA,
           "candidate source or APK mismatch")
    expect(manifest.get("trust") == {
        "independent_audit": False, "rollback_test": False,
        "router_test": False, "signed_provenance": False,
    }, "unsigned original lab manifest trust state changed")
    files = manifest.get("files_sha256")
    expect(isinstance(files, dict) and len(files) >= 15,
           "missing complete original manifest inventory")
    for name, claimed in files.items():
        expect(isinstance(claimed, str) and
               re.fullmatch(r"[0-9a-f]{64}", claimed),
               "invalid stored artifact SHA256")
        expect(digest(read(root, name, max_bytes=4_000_000)) == claimed,
               "artifact file digest mismatch: " + name)
    expect(files.get(APK) == APK_SHA, "APK absent from manifest")
    expect(text(root, "source-commit.txt").strip() == COMMIT and
           text(root, "source-tree.txt").strip() == TREE,
           "source pin files diverge")
    expect(digest(read(root, APK, max_bytes=4_000_000)) == APK_SHA,
           "candidate APK digest mismatch")
    expect(digest(read(root, OLD_APK, max_bytes=4_000_000)) == OLD_SHA,
           "baseline APK bytes missing or incompatible")

    metadata = text(root, "apk-metadata.txt")
    for tag in ("name: usteer-ng", "version: 0.2.0-r24",
                "arch: aarch64_cortex-a53", "post-install:",
                "pre-deinstall:", "post-upgrade:",
                "usteer=0.2.0-r24", "usteer-ng-any"):
        expect(tag in metadata, "candidate APK metadata missing: " + tag)
    match = re.search(r"(?m)^  depends: # 6 items\s*$\n"
                      r"((?:    - [a-zA-Z0-9_-]+\n){6})", metadata)
    expect(bool(match), "APK dependency block format changed")
    deps = frozenset(re.findall(r"(?m)^    - (.+)$", match.group(1)))
    expect(deps == DEPS, "candidate direct dependency set mismatch")
    abi = json.loads(text(root, "RC2-ABI-REPORT.json"))
    expect(abi.get("candidate") == "usteer-ng-0.2.0-r24" and
           frozenset(abi.get("direct_apk_dependencies", [])) == DEPS and
           frozenset(abi.get("needed_sonames", [])) == SONAMES,
           "ELF ABI report mismatches APK metadata")
    expect(abi.get("device_libraries_verified") is False and
           abi.get("rollback_package_verified") is False and
           abi.get("install_authorized") is False,
           "ABI report improperly claims physical validation")

    expect(text(root, "rc218-result.txt").strip() ==
           "upgrade_downgrade=PASS", "synthetic transaction missing")
    expect("Upgrading usteer-ng (0.0.1-r1 -> 0.2.0-r24)" in
           text(root, "rc218-upgrade.plan"), "synthetic upgrade not proven")
    expect("Downgrading usteer-ng (0.2.0-r24 -> 0.0.1-r1)" in
           text(root, "rc218-downgrade.plan"), "synthetic rollback not proven")
    before = text(root, "rc218-world-before.txt").splitlines()
    after = text(root, "rc218-world-after-downgrade.txt").splitlines()
    expect(sorted(before) == sorted(after),
           "synthetic world constraint set not restored")
    expect("luci-app-usteer" in "\n".join(before),
           "synthetic reverse-dependency model disappeared")
    return {
        "status": "PASS",
        "scope": "verified_original_unsigned_lab_artifact_only",
        "commit": COMMIT,
        "tree": TREE,
        "candidate_apk_sha256": APK_SHA,
        "rollback_reference_sha256": OLD_SHA,
        "candidate_direct_dependencies": sorted(DEPS),
        "synthetic_upgrade_downgrade": "PASS_SYNTHETIC_ONLY",
        "target_libraries_verified": False,
        "candidate_signed_provenance_verified": False,
    }


def audit_inventory_v2(lines):
    """Strict schema for partial privacy-safe, *unattested* target observations.

    Package labels, a targeted world subset and canonical SONAME path presence
    are useful diagnostics, NOT a complete installed APK database, dependency
    resolver proof, signed provenance or runtime ABI validation.
    """
    expect(lines[0] == "W6X_R24_READONLY_INVENTORY_V2" and
           lines[-1] == "END_W6X_R24_READONLY_INVENTORY_V2" and
           len(lines) <= 200, "invalid/incomplete V2 markers")
    allowed = {
        "installation_authorized", "collection_mode",
        "soname_observation_scope", "DISTRIB_ID", "DISTRIB_RELEASE",
        "DISTRIB_REVISION", "DISTRIB_TARGET", "DISTRIB_ARCH",
        "uname_machine", "uname_kernel", "apk_primary_arch",
        "apk_present", "apk_world_targeted_readable", "apk_world_sha256",
        "usteerd_binary_present", "usteerd_sha256",
        "usteer_config_sha256", "wireless_config_sha256",
        "usteer_init_sha256", "usteer_service_enabled",
        "usteerd_process_running", "ubus_usteer_present",
        "overlay_available_kib", "mem_available_kib",
    }
    package_family = re.compile(
        r"(?:usteer-ng|usteer|luci-app-usteer|libblobmsg-json[0-9]*|"
        r"libubox[0-9]*|libubus[0-9]*|libjson-c[0-9]*|"
        r"libnl-tiny[0-9]*|libgcc[0-9]*|libc|hostapd[^-]*|"
        r"wpad[^-]*)(?:-|$)")
    safe_package = re.compile(r"[A-Za-z0-9_.+~:-]{1,160}")
    safe_world = re.compile(
        # Standard target constraints and APKv3 local-file content pins
        # are distinct grammars. Validate the complete identity digest;
        # do not treat '><' as a greater/less-than comparison.
        r"(?:"
        r"!?(?:usteer-ng|usteer|luci-app-usteer)"
        r"(?:(?:>=|<=|=|~|<|>|@)[A-Za-z0-9_.+~:-]+)?"
        r"|"
        r"(?:usteer-ng|usteer|luci-app-usteer)"
        r"><Q1[A-Za-z0-9+/]{27}="
        r")")
    seen = {}
    pkgs, world, sonames = set(), set(), {}
    for line in lines[1:-1]:
        expect("=" in line and len(line) <= 220,
               "unsafe/malformed V2 inventory line")
        key, value = line.split("=", 1)
        if key == "pkg":
            expect(bool(safe_package.fullmatch(value) and
                        package_family.match(value)) and value not in pkgs and
                   len(pkgs) < 80, "unapproved/duplicate package label")
            pkgs.add(value)
        elif key == "world_target":
            expect(bool(safe_world.fullmatch(value)) and
                   value not in world and len(world) < 20,
                   "unapproved/duplicate world constraint")
            world.add(value)
        elif key == "soname":
            expect(":" in value, "unparseable SONAME observation")
            soname, status = value.rsplit(":", 1)
            expect(soname in SONAMES and soname not in sonames and
                   status in ("present", "absent"),
                   "unapproved/duplicate SONAME observation")
            sonames[soname] = status
        else:
            expect(key in allowed and key not in seen and
                   bool(re.fullmatch(r"[A-Za-z0-9_./-]{1,160}", value)),
                   "unknown/duplicate/potentially sensitive V2 field")
            seen[key] = value
    expect(seen.get("installation_authorized") == "false" and
           seen.get("collection_mode") == "readonly" and
           seen.get("soname_observation_scope") == "path_presence_only",
           "inventory attempting to authorize installation or claim ABI")
    expect(set(sonames) == SONAMES, "missing canonical SONAME observations")
    expect(seen.get("apk_present") in ("true", "false") and
           seen.get("apk_world_targeted_readable") in ("true", "false"),
           "APK state ambiguous")
    expect(seen.get("DISTRIB_ID") and seen.get("DISTRIB_RELEASE") and
           seen.get("DISTRIB_TARGET") and seen.get("DISTRIB_ARCH") and
           seen.get("apk_primary_arch"),
           "missing target identity fields")
    for key in ("usteerd_sha256", "usteer_config_sha256",
                "wireless_config_sha256", "usteer_init_sha256",
                "apk_world_sha256"):
        expect(re.fullmatch(r"(?:[a-f0-9]{64}|UNAVAILABLE)",
                            seen.get(key, "")),
               "invalid/missing checksum field: " + key)
    expect(seen.get("apk_world_targeted_readable") != "false" or
           seen["apk_world_sha256"] == "UNAVAILABLE",
           "world not readable but checksum claimed")
    for key in ("overlay_available_kib", "mem_available_kib"):
        expect(re.fullmatch(r"(?:[0-9]+|UNAVAILABLE)",
                            seen.get(key, "")),
               "invalid/missing resource field")
    claimed_arch = (
        seen.get("DISTRIB_ARCH") == "aarch64_cortex-a53" and
        seen.get("apk_primary_arch") == "aarch64_cortex-a53")
    claimed_fw = (seen.get("DISTRIB_TARGET") == "mediatek/filogic" and
                  seen.get("DISTRIB_RELEASE") == "25.12.6")
    return {
        "status": "CAPTURE_PROVIDED_UNATTESTED",
        "scope": "privacy_safe_targeted_partial_snapshot",
        "inventory_schema": "v2",
        "claimed_firmware_architecture_match": bool(claimed_arch and claimed_fw),
        "candidate_dependencies_named_in_capture":
            sorted(dep for dep in DEPS
                   if any(p == dep or p.startswith(dep + "-") for p in pkgs)),
        "needed_sonames_present_in_standard_paths":
            sorted(k for k, v in sonames.items() if v == "present"),
        "needed_sonames_absent_in_standard_paths":
            sorted(k for k, v in sonames.items() if v == "absent"),
        "usteer_luci_package_label_present":
            any(p.startswith("luci-app-usteer-") for p in pkgs),
        "targeted_world_constraints": sorted(world),
        "apk_world_hash_available": (
            seen["apk_world_sha256"] != "UNAVAILABLE"),
        "full_target_package_database_captured": False,
        "target_dynamic_library_abi_verified": False,
        "target_reverse_dependencies_verified": False,
        "router_read_only_claim_not_independently_attested": True,
    }


def audit_inventory(path):
    if path is None:
        return {"status": "NOT_PROVIDED", "scope": "no_target_contact"}
    expect(not path.is_symlink() and path.is_file(), "inventory is not regular")
    raw = path.read_text("utf-8")
    expect(len(raw) <= 80_000, "oversize inventory")
    lines = raw.splitlines()
    if lines and lines[0] == "W6X_R24_READONLY_INVENTORY_V2":
        return audit_inventory_v2(lines)
    expect(lines and lines[0] == "W6X_RC217_READONLY_INVENTORY_V1"
           and lines[-1] == "END_W6X_RC217_INVENTORY",
           "not a complete supported privacy-safe inventory")
    allowed = {"DISTRIB_ID", "DISTRIB_RELEASE", "DISTRIB_REVISION",
               "DISTRIB_TARGET", "DISTRIB_ARCH", "uname_machine",
               "uname_kernel", "apk_present", "usteerd_binary_present",
               "usteerd_sha256", "usteer_config_sha256",
               "wireless_config_sha256", "usteer_init_sha256",
               "usteer_service_enabled", "usteerd_process_running",
               "ubus_usteer_present", "overlay_available_kib",
               "mem_available_kib", "installation_authorized"}
    found = {}
    package_lines = []
    for line in lines[1:-1]:
        expect("=" in line, "malformed inventory line")
        key, value = line.split("=", 1)
        if key == "pkg":
            expect(bool(re.fullmatch(r"[A-Za-z0-9_.+~:-]+", value)),
                   "invalid package label in inventory")
            package_lines.append(value)
        else:
            expect(key in allowed and key not in found and
                   len(value) < 160 and
                   bool(re.fullmatch(r"[A-Za-z0-9_./-]+", value)),
                   "unknown or potentially sensitive inventory field")
            found[key] = value
    claimed_target = found.get("DISTRIB_TARGET") == "mediatek/filogic"
    claimed_arch = found.get("DISTRIB_ARCH") == "aarch64_cortex-a53"
    claimed_release = found.get("DISTRIB_RELEASE") == "25.12.6"
    return {
        "status": "CAPTURE_PROVIDED_UNATTESTED",
        "scope": "read_only_privacy_safe_summary_not_actual_apk_db",
        "claimed_firmware_architecture_match":
            bool(claimed_target and claimed_arch and claimed_release),
        "candidate_dependencies_named_in_capture":
            sorted(dep for dep in DEPS
                   if any(p == dep or p.startswith(dep + "-")
                          for p in package_lines)),
        "full_target_package_database_captured": False,
        "router_read_only_claim_not_independently_attested": True,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("artifact", type=pathlib.Path,
                        help="extracted original CI #90 artifact directory")
    parser.add_argument("--inventory", type=pathlib.Path,
                        help="optional existing privacy-safe read-only capture")
    parser.add_argument("--output", type=pathlib.Path,
                        help="optional JSON report path (not inside artifact)")
    args = parser.parse_args()
    try:
        evidence = audit_artifact(args.artifact)
        inventory = audit_inventory(args.inventory)
        result = {
            "schema": "w6x-r24-offline-readiness-v1",
            "candidate": evidence,
            "inventory": inventory,
            "outstanding_hardware_release_gates": list(BLOCKED),
            "release_status": "BLOCKED",
            "installation_authorized": False,
            "physical_router_accessed": False,
            "physical_router_modified": False,
        }
        out = json.dumps(result, indent=2, sort_keys=True) + "\n"
        if args.output:
            expect(args.output.resolve() != args.artifact.resolve() and
                   args.artifact.resolve() not in args.output.resolve().parents,
                   "do not write into signed-off CI archive")
            args.output.write_text(out, encoding="utf-8")
        else:
            sys.stdout.write(out)
    except (ValueError, OSError, UnicodeError, json.JSONDecodeError) as ex:
        print("FAIL_CLOSED: " + str(ex), file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
