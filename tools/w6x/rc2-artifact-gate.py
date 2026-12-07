#!/usr/bin/env python3
"""Read-only W6x lab artifact integrity gate; NO installation capabilities."""
import argparse
import hashlib
import json
import pathlib
import re
import sys

BASE = "64900e756efa667774214f9c6b17c113222e01f7"
PACKAGES = "093d551675b1119a06ef224d419905e8d6b2af1a"
FILES = ("SHA256SUMS", "source-commit.txt", "build-commit.txt",
         "source-tree.txt", "source.sha256", "base-feed-commit.txt",
         "packages-feed-commit.txt", "feeds.buildinfo", "feeds.conf",
         "usteerd-elf.txt", "apk-metadata.txt", "build-environment.txt",
         "RC2-ABI-REPORT.json", "apk-payload-modes.txt")
SHA40 = re.compile(r"[0-9a-f]{40}\Z")
SHA64 = re.compile(r"[0-9a-f]{64}\Z")
VERSION = re.compile(r"0\.2\.0-r[1-9][0-9]*\Z")


class GateError(Exception):
    pass


def require(ok, detail):
    if not ok:
        raise GateError(detail)


def safe_file(folder, name):
    require(name == pathlib.PurePath(name).name and "/" not in name
            and "\\" not in name, "invalid artifact name")
    path = folder / name
    require(not path.is_symlink() and path.is_file(),
            "missing or symlinked file: " + name)
    return path


def textfile(folder, name):
    data = safe_file(folder, name).read_bytes()
    require(len(data) < 2000000, "oversized metadata: " + name)
    return data.decode("utf-8").strip()


def digest(path):
    obj = hashlib.sha256()
    with path.open("rb") as stream:
        for part in iter(lambda: stream.read(1048576), b""):
            obj.update(part)
    return obj.hexdigest()


def snapshot(folder, commit, version):
    require(SHA40.fullmatch(commit) is not None, "bad expected commit")
    require(VERSION.fullmatch(version) is not None, "bad expected version")
    apk_name = "usteer-ng-" + version + ".apk"
    apk_list = sorted(p.name for p in folder.glob("*.apk"))
    require(apk_list == [apk_name], "not exactly one version-matched APK")
    apk = safe_file(folder, apk_name)
    require(apk.stat().st_size > 0, "empty APK")
    for name in FILES:
        safe_file(folder, name)
    line = textfile(folder, "SHA256SUMS")
    match = re.fullmatch(r"([0-9a-f]{64})  (?:\./)?(usteer-ng-0\.2\.0-r[1-9][0-9]*\.apk)", line)
    require(match is not None and match.group(2) == apk_name,
            "bad SHA256SUMS format/package name")
    value = digest(apk)
    require(match.group(1) == value, "APK checksum mismatch")
    require(textfile(folder, "source-commit.txt") == commit, "source commit mismatch")
    require(textfile(folder, "build-commit.txt") == commit, "build commit mismatch")
    tree = textfile(folder, "source-tree.txt")
    require(SHA40.fullmatch(tree) is not None, "invalid source tree SHA")
    require(textfile(folder, "base-feed-commit.txt") == BASE, "base feed mismatch")
    require(textfile(folder, "packages-feed-commit.txt") == "Packages feed: " + PACKAGES,
            "packages feed mismatch")
    require(re.fullmatch(r"[0-9a-f]{64}  source\.tar",
            textfile(folder, "source.sha256")) is not None, "source digest record malformed")
    elf = textfile(folder, "usteerd-elf.txt")
    require("AArch64" in elf and "ld-musl-aarch64.so.1" in elf,
            "target ELF evidence absent")
    apk_metadata = textfile(folder, "apk-metadata.txt")
    require(bool(apk_metadata), "empty APK metadata record")
    require(textfile(folder, "apk-payload-modes.txt").splitlines() == [
        "755 etc/init.d/usteer", "755 sbin/usteerd", "644 etc/config/usteer"],
        "unexpected extracted APK payload modes")
    filenames = FILES + (apk_name,)
    return {
        "schema_version": 1,
        "scope": "LAB_ONLY_DO_NOT_INSTALL",
        "package": "usteer-ng", "version": version,
        "openwrt": "25.12.6", "target": "mediatek/filogic",
        "architecture": "aarch64_cortex-a53",
        "source_commit": commit, "source_tree": tree,
        "apk": apk_name, "apk_sha256": value,
        "apk_metadata_dump_available": "APK metadata dump unavailable" not in apk_metadata,
        "feed_pins": {"base": BASE, "packages": PACKAGES},
        "files_sha256": {name: digest(safe_file(folder, name)) for name in filenames},
        "trust": {"signed_provenance": False, "independent_audit": False,
                  "router_test": False, "rollback_test": False},
    }


def main():
    parser = argparse.ArgumentParser(
        description="Inspect lab build only: no network, router or install actions")
    parser.add_argument("action", choices=("capture", "verify"))
    parser.add_argument("folder", type=pathlib.Path)
    parser.add_argument("--commit", required=True)
    parser.add_argument("--version", required=True)
    parser.add_argument("--external-apk-sha256",
                        help="APK digest independently obtained through a trusted channel")
    args = parser.parse_args()
    require(args.folder.is_dir() and not args.folder.is_symlink(),
            "bad bundle directory")
    expected = snapshot(args.folder, args.commit, args.version)
    if args.external_apk_sha256:
        require(SHA64.fullmatch(args.external_apk_sha256) is not None,
                "malformed independent digest")
        require(expected["apk_sha256"] == args.external_apk_sha256,
                "external APK checksum mismatch")
    manifest = args.folder / "RC2-LAB-MANIFEST.json"
    if args.action == "capture":
        with manifest.open("x", encoding="utf-8") as output:
            output.write(json.dumps(expected, indent=2, sort_keys=True) + "\n")
        print("PASS: unsigned lab manifest captured")
    else:
        actual = json.loads(textfile(args.folder, "RC2-LAB-MANIFEST.json"))
        require(actual == expected, "manifest or artifact files changed")
        print("PASS: laboratory bundle internally consistent")
    if not args.external_apk_sha256:
        print("NOTICE: no independent APK digest supplied")
    if not expected["apk_metadata_dump_available"]:
        print("WARNING: APK metadata dump unavailable; release remains blocked")
    print("BLOCKED: not a signature, independent audit, or installation approval")


if __name__ == "__main__":
    try:
        main()
    except (GateError, OSError, ValueError, UnicodeDecodeError) as exc:
        print("FAIL CLOSED: " + str(exc), file=sys.stderr)
        sys.exit(1)
