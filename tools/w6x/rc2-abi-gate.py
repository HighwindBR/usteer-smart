#!/usr/bin/env python3
"""Offline r21 ELF/APK ABI evidence consistency gate, not device validation."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import sys

BASE_PIN = "64900e756efa667774214f9c6b17c113222e01f7"
DIRECT = {
    "libubox.so.20260213": "libubox20260213",
    "libubus.so.20251202": "libubus20251202",
    "libblobmsg_json.so.20260213": "libblobmsg-json20260213",
    "libjson-c.so.5": "libjson-c5",
    "libnl-tiny.so.1": "libnl-tiny1",
    "libc.so": "libc",
}
TRANSITIVE = "libgcc_s.so.1"
NAME = "RC2-ABI-REPORT.json"


class GateError(Exception):
    pass


def check(ok, msg):
    if not ok:
        raise GateError(msg)


def read(folder, name):
    p = folder / name
    check(p.is_file() and not p.is_symlink(), "missing or symlinked " + name)
    check(p.stat().st_size < 2000000, "oversized metadata")
    return p.read_text("utf-8")


def scan(folder):
    meta = read(folder, "apk-metadata.txt")
    elf = read(folder, "usteerd-elf.txt")
    check(read(folder, "base-feed-commit.txt").strip() == BASE_PIN,
          "wrong pinned OpenWrt source")
    for pattern in (r"(?m)^  name: usteer-ng$",
                    r"(?m)^  version: 0\.2\.0-r21$",
                    r"(?m)^  arch: aarch64_cortex-a53$"):
        check(re.search(pattern, meta), "incorrect APK identity or architecture")
    check("- name: usteerd" in meta, "missing packaged daemon")
    found = re.search(r"(?m)^  depends: # \d+ items\n((?:    - [^\n]+\n)+)", meta)
    check(found is not None, "missing direct package dependency list")
    dependencies = [v.strip()[2:] for v in found.group(1).splitlines()]
    check(len(dependencies) == len(set(dependencies)) and
          set(dependencies) == set(DIRECT.values()),
          "APK dependencies inconsistent with known r21 shared libraries")
    check(re.search(r"Machine:\s+AArch64", elf) and
          "ld-musl-aarch64.so.1" in elf, "unexpected target ELF ABI")
    check(not re.search(r"\((?:RPATH|RUNPATH)\)", elf),
          "unexpected runtime search path")
    sonames = re.findall(r"\(NEEDED\)\s+Shared library:\s+\[([^\]]+)\]", elf)
    check(len(sonames) == len(set(sonames)) and
          set(sonames) == set(DIRECT) | {TRANSITIVE},
          "unrecognized or missing ELF shared library")
    # Pinned OpenWrt package/libs/toolchain/Makefile:
    # Package/libc/Default DEPENDS:=+libgcc; libgcc installs libgcc_s.so.*.
    return {
        "schema": 1, "scope": "LAB_ONLY_UNVERIFIED_ON_ROUTER",
        "candidate": "usteer-ng-0.2.0-r21", "source_pin": BASE_PIN,
        "needed_sonames": sorted(sonames),
        "direct_apk_dependencies": sorted(dependencies),
        "libgcc_indirect": {"soname": TRANSITIVE, "through": "libc",
                            "expected_package": "libgcc1"},
        "elf_sha256": hashlib.sha256(elf.encode()).hexdigest(),
        "metadata_sha256": hashlib.sha256(meta.encode()).hexdigest(),
        "device_libraries_verified": False,
        "rollback_package_verified": False,
        "install_authorized": False,
    }


def main():
    p = argparse.ArgumentParser(description="Offline r21 ABI evidence check")
    p.add_argument("mode", choices=("capture", "verify"))
    p.add_argument("folder", type=Path)
    a = p.parse_args()
    check(a.folder.is_dir() and not a.folder.is_symlink(), "unsafe bundle")
    result = scan(a.folder)
    report = a.folder / NAME
    if a.mode == "capture":
        with report.open("x", encoding="utf-8") as dest:
            json.dump(result, dest, sort_keys=True, indent=2)
            dest.write("\n")
    else:
        check(report.is_file() and not report.is_symlink(), "ABI report missing")
        check(json.loads(report.read_text("utf-8")) == result,
              "ABI report mismatch")
    print("PASS: real r21 ELF NEEDED consistent with APK dependencies")
    print("NOTICE: libgcc1 transitively expected from libc in pinned OpenWrt")
    print("BLOCKED: real W6x runtime, signer and rollback remain unverified")


if __name__ == "__main__":
    try:
        main()
    except (GateError, OSError, ValueError, UnicodeError) as e:
        print("FAIL CLOSED: " + str(e), file=sys.stderr)
        sys.exit(1)
