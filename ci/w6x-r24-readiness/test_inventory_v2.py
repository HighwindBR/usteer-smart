#!/usr/bin/env python3
"""Synthetic V2 target-inventory parser controls: NEVER execute a router command."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

CHECK = Path(__file__).with_name("check.py")
SONAMES = [
    "libblobmsg_json.so.20260213", "libc.so", "libgcc_s.so.1",
    "libjson-c.so.5", "libnl-tiny.so.1", "libubox.so.20260213",
    "libubus.so.20251202",
]
BUNDLE = Path(os.environ.get("W6X_R24_BUNDLE", "/nonexistent"))


def fixture():
    parts = [
        "W6X_R24_READONLY_INVENTORY_V2",
        "installation_authorized=false",
        "collection_mode=readonly",
        "soname_observation_scope=path_presence_only",
        "DISTRIB_ID=OpenWrt",
        "DISTRIB_RELEASE=25.12.6",
        "DISTRIB_REVISION=r33311",
        "DISTRIB_TARGET=mediatek/filogic",
        "DISTRIB_ARCH=aarch64_cortex-a53",
        "uname_machine=aarch64",
        "uname_kernel=6.12.112",
        "apk_primary_arch=aarch64_cortex-a53",
        "apk_present=true",
        "apk_world_targeted_readable=true",
        "apk_world_sha256=" + "a" * 64,
        "pkg=usteer-ng-0.0.1-r1",
        "pkg=libubox20260213-2026.02.13-r1",
        "pkg=libubus20251202-2025.12.02-r1",
        "pkg=luci-app-usteer-1-r1",
        "world_target=usteer-ng=0.0.1-r1",
        "world_target=luci-app-usteer",
        "world_target=!usteer",
    ]
    parts += ["soname=" + n + ":present" for n in SONAMES]
    parts += [
        "usteerd_binary_present=true",
        "usteerd_sha256=" + "b" * 64,
        "usteer_config_sha256=" + "c" * 64,
        "wireless_config_sha256=" + "d" * 64,
        "usteer_init_sha256=" + "e" * 64,
        "usteer_service_enabled=true",
        "usteerd_process_running=true",
        "ubus_usteer_present=true",
        "overlay_available_kib=45213",
        "mem_available_kib=777777",
        "END_W6X_R24_READONLY_INVENTORY_V2",
    ]
    return parts


class V2SchemaTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not BUNDLE.is_dir():
            raise RuntimeError("W6X_R24_BUNDLE is mandatory")

    def setUp(self):
        self.work = tempfile.TemporaryDirectory(prefix="w6x-r24-v2-")
        self.addCleanup(self.work.cleanup)
        self.inventory = Path(self.work.name) / "synthetic-inventory.txt"

    def run_inventory(self, lines):
        self.inventory.write_text("\n".join(lines) + "\n")
        return subprocess.run(
            [sys.executable, str(CHECK), str(BUNDLE),
             "--inventory", str(self.inventory)],
            capture_output=True, text=True, timeout=25, check=False,
        )

    def test_valid_target_observations_never_authorize_release(self):
        res = self.run_inventory(fixture())
        self.assertEqual(res.returncode, 0, res.stderr)
        doc = json.loads(res.stdout)
        v2 = doc["inventory"]
        self.assertEqual(v2["inventory_schema"], "v2")
        self.assertTrue(v2["claimed_firmware_architecture_match"])
        self.assertEqual(len(v2["needed_sonames_present_in_standard_paths"]), 7)
        self.assertTrue(v2["usteer_luci_package_label_present"])
        self.assertEqual(len(v2["targeted_world_constraints"]), 3)
        self.assertFalse(v2["full_target_package_database_captured"])
        self.assertFalse(v2["target_dynamic_library_abi_verified"])
        self.assertFalse(v2["target_reverse_dependencies_verified"])
        self.assertTrue(v2["router_read_only_claim_not_independently_attested"])
        self.assertEqual(doc["release_status"], "BLOCKED")
        self.assertFalse(doc["installation_authorized"])

    def test_missing_soname_reports_gap_not_pass(self):
        data = fixture()
        data[data.index("soname=libubox.so.20260213:present")] = (
            "soname=libubox.so.20260213:absent")
        res = self.run_inventory(data)
        self.assertEqual(res.returncode, 0, res.stderr)
        report = json.loads(res.stdout)
        self.assertIn("libubox.so.20260213",
                      report["inventory"]["needed_sonames_absent_in_standard_paths"])
        self.assertEqual(report["release_status"], "BLOCKED")

    def test_absent_soname_entry_or_duplicate_fails_closed(self):
        original = fixture()
        for changed in (
            [s for s in original if s != "soname=libc.so:present"],
            original[:-1] + ["soname=libc.so:absent", original[-1]],
            original[:-1] + ["soname=libsecret.so:present", original[-1]],
        ):
            self.assertEqual(self.run_inventory(changed).returncode, 2)

    def test_world_constraints_must_be_targeted_and_sanitized(self):
        for extra in (
            "world_target=unrelated-business-package",
            "world_target=usteer-ng;cat_/etc/shadow",
            "world_target=usteer-ng=1.0-r1;id",
        ):
            data = fixture()
            data.insert(-1, extra)
            self.assertEqual(self.run_inventory(data).returncode, 2)

    def test_sensitive_or_misleading_metadata_rejected(self):
        for bad in (
            "SSID=Omena", "MAC=ab:cd:ef:12:34:56",
            "full_target_package_database_captured=true",
            "installation_authorized=true",
            "collection_mode=install",
            "soname_observation_scope=verified_runtime_abi",
        ):
            data = fixture()
            key = bad.split("=", 1)[0]
            data = [line for line in data if not line.startswith(key + "=")]
            data.insert(-1, bad)
            self.assertEqual(self.run_inventory(data).returncode, 2,
                             "Accepted unauthorized/sensitive V2: " + bad)

    def test_duplicate_and_malformed_values_rejected(self):
        original = fixture()
        variants = [
            original[:-1] + ["pkg=usteer-ng-0.0.1-r1", original[-1]],
            original[:-1] + ["apk_world_sha256=ABCD", original[-1]],
            original[:-1] + ["pkg=not-whitelisted-1-r1", original[-1]],
            original[:-1] + ["world_target=usteer-ng==1", original[-1]],
            original[:-1] + ["uname_machine=aarch64", original[-1]],
        ]
        for v in variants:
            self.assertEqual(self.run_inventory(v).returncode, 2)

    def test_wrong_arch_is_not_upgrade_permission(self):
        data = fixture()
        data[data.index("apk_primary_arch=aarch64_cortex-a53")] = (
            "apk_primary_arch=aarch64_generic")
        result = self.run_inventory(data)
        self.assertEqual(result.returncode, 0, result.stderr)
        out = json.loads(result.stdout)
        self.assertFalse(out["inventory"]["claimed_firmware_architecture_match"])
        self.assertFalse(out["installation_authorized"])

    def test_actual_baseline_apk_world_content_pin(self):
        # The value comes from the public CI #90 r1 synthetic world fixture.
        # The user-supplied physical V2 inventory independently carried the
        # exact same package-content identity, but is not an APK DB clone.
        original = fixture()
        old = "world_target=usteer-ng=0.0.1-r1"
        pin = "world_target=usteer-ng><Q1xh62uZ8hXIGYZbWn7oKbmY1tU7M="
        original[original.index(old)] = pin
        original[original.index("world_target=!usteer")] = "world_target=usteer"
        result = self.run_inventory(original)
        self.assertEqual(result.returncode, 0, result.stderr)
        report = json.loads(result.stdout)
        self.assertIn(pin.split("=", 1)[1],
                      report["inventory"]["targeted_world_constraints"])
        self.assertEqual(report["release_status"], "BLOCKED")
        self.assertFalse(report["inventory"]["full_target_package_database_captured"])

    def test_apk_identity_base64_slash_and_plus_allowed(self):
        import base64
        for byte in (253, 254, 255):
            content_digest = base64.b64encode(bytes([byte] * 20)).decode()
            pin = "world_target=usteer-ng><Q1" + content_digest
            original = fixture()
            original[original.index("world_target=usteer-ng=0.0.1-r1")] = pin
            self.assertEqual(self.run_inventory(original).returncode, 0)

    def test_invalid_content_identity_pins_rejected(self):
        valid = "world_target=usteer-ng><Q1xh62uZ8hXIGYZbWn7oKbmY1tU7M="
        for pin in (
            valid[:-1], valid + "=", valid.replace("Q1", "Q2", 1),
            "world_target=usteer-ng><Q1short=",
            valid.replace("Q1xh", "Q1x;h", 1),
            "world_target=usteer-ng><Q1" + ("!" * 27) + "=",
        ):
            original = fixture()
            original[original.index("world_target=usteer-ng=0.0.1-r1")] = pin
            self.assertEqual(self.run_inventory(original).returncode, 2,
                             "accepted invalid content pin: " + pin)

    def test_shell_world_filter_preserves_pins_without_other_world_entries(self):
        script = Path(__file__).with_name("w6x-inventory-v2.sh").read_text()
        # Isolate exactly the awk source used to read the targeted APK world.
        world = script.index("if [ -r /etc/apk/world ]")
        start = script.index("    awk '\n", world) + len("    awk '\n")
        end = script.index("\n    ' /etc/apk/world", start)
        awk_program = script[start:end]
        # The subprocess receives synthetic stdin ONLY, never the real world.
        import base64
        x = "usteer-ng><Q1" + base64.b64encode(bytes([253] * 20)).decode()
        inp = "\n".join((x, "luci-app-usteer", "usteer",
                         "unrelated-package><Q1abcd", "secret=example")) + "\n"
        p = subprocess.run(["awk", awk_program], input=inp,
                           capture_output=True, text=True, check=False)
        self.assertEqual(p.returncode, 0, p.stderr)
        self.assertEqual(p.stdout.splitlines(),
                         ["world_target=" + x,
                          "world_target=luci-app-usteer",
                          "world_target=usteer"])

    def test_shell_inventory_has_no_syntax_errors(self):
        shell = Path(__file__).with_name("w6x-inventory-v2.sh")
        result = subprocess.run(["sh", "-n", str(shell)],
                                capture_output=True, text=True, check=False)
        self.assertEqual(result.returncode, 0, result.stderr)


if __name__ == "__main__":
    unittest.main()
