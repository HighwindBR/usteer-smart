#!/usr/bin/env python3
"""Real CI90 APKs, disposable signer, no releases or hardware."""
import hashlib
import json
import subprocess
import sys
import tempfile
from pathlib import Path
from verify_manifest import COMMIT, TREE, ORIGINALS, digest, verify
from bundle_preflight import check, check_control_equivalence
from installer_check import evaluate
from installer_stage import stage, FILES
import stat

CLI = Path(__file__).with_name("installer.py")


def run(*args):
    return subprocess.run(list(map(str, args)), check=True, capture_output=True, timeout=90).stdout


def require(ok, reason):
    if not ok:
        raise RuntimeError(reason)


def main():
    apk, artifact, evidence = map(Path, sys.argv[1:])
    apk, artifact, evidence = apk.resolve(), artifact.resolve(), evidence.resolve()
    with tempfile.TemporaryDirectory(prefix="r24-real-manifest-lab-") as temp:
        root = Path(temp)
        bundle = root / "bundle"
        bundle.mkdir()
        for d in ("original", "signed"):
            (bundle / d).mkdir()
        key = root / "lab-private.pem"
        pub = bundle / "public.pem"
        run("openssl", "genpkey", "-algorithm", "RSA", "-pkeyopt", "rsa_keygen_bits:3072", "-out", key)
        run("openssl", "pkey", "-in", key, "-pubout", "-out", pub)
        fp = digest(run("openssl", "pkey", "-pubin", "-in", pub, "-outform", "DER"))
        names = list(ORIGINALS)
        source = {names[0]: artifact / "rc218-old" / names[0], names[1]: artifact / names[1]}
        signed = {}
        for name, path in source.items():
            data = path.read_bytes()
            require(digest(data) == ORIGINALS[name], "original hash mismatch")
            (bundle / "original" / name).write_bytes(data)
            output = bundle / "signed" / name
            output.write_bytes(data)
            run(apk, "--allow-untrusted", "adbsign", "--sign-key", key, output)
            signed[name] = output.read_bytes()

        def sign_manifest():
            m = {"schema": 1, "commit": COMMIT, "tree": TREE, "arch": "aarch64_cortex-a53",
                 "packages": {name: {"original_sha256": ORIGINALS[name],
                                "signed_sha256": digest((bundle / "signed" / name).read_bytes())} for name in names}}
            manifest = bundle / "manifest.json"
            manifest.write_bytes(json.dumps(m, sort_keys=True).encode())
            run("openssl", "dgst", "-sha256", "-sign", key, "-out", bundle / "manifest.sig", manifest)

        results = []
        sign_manifest()
        good = check(bundle, fp, apk)
        require(good["bundle_preflight"] == "PASS" and good["installation_authorized"] is False, "positive control")
        results.append("PASS real signed bundle")
        require(all(p["sdk_control_dump_equivalence"] == "PASS" for p in good["packages"].values()),
                "control metadata not checked for both packages")
        results.append("PASS SDK control metadata and hooks unchanged for both real signed APKs")
        # Negative control on the actual decoded control dump, not a forged APK.
        # No package writes or script execution. A distinct signature annotation
        # may differ; any other metadata or script text change must fail.
        raw = run(apk, "--no-network", "--allow-untrusted", "adbdump", source[names[1]])
        check_control_equivalence(raw, raw + b"# sig synthetic annotation\n")
        for label, old, new in (
            ("dependency", b"libjson-c5", b"libjson-c6"),
            ("hook", b"default_postinst", b"changed_postinst"),
        ):
            require(old in raw, "negative control missing expected field: " + label)
            changed = raw.replace(old, new, 1)
            try:
                check_control_equivalence(raw, changed)
            except ValueError as exc:
                require("control metadata differs" in str(exc), "unexpected metadata rejection")
                results.append("PASS decoded " + label + " change rejected")
            else:
                raise RuntimeError("changed metadata accepted: " + label)
        combined = evaluate(artifact, bundle, fp, apk)
        require(combined["offline_checks"] == "PASS" and combined["target_observations"]["status"] == "NOT_PROVIDED"
                and combined["target_closure"] == "BLOCKED" and combined["installation_authorized"] is False,
                "missing inventory must not authorize installation")
        results.append("PASS combined original and signed distribution check, target missing stays blocked")
        (evidence / "installer-check.json").write_text(json.dumps(combined, indent=2))
        # Synthetic schema-only observation; no user capture or router commands.
        import target_readiness as target
        inv = root / "inventory.txt"
        lines = ["W6X_R24_READONLY_INVENTORY_V2", "installation_authorized=false",
                 "collection_mode=readonly", "soname_observation_scope=path_presence_only",
                 "DISTRIB_ID=OpenWrt", "DISTRIB_RELEASE=25.12.6", "DISTRIB_TARGET=mediatek/filogic",
                 "DISTRIB_ARCH=aarch64_cortex-a53", "apk_primary_arch=aarch64_cortex-a53",
                 "apk_present=true", "apk_world_targeted_readable=true", "apk_world_sha256=" + "a"*64,
                 "usteerd_sha256=" + "b"*64, "usteer_config_sha256=" + "c"*64,
                 "wireless_config_sha256=" + "d"*64, "usteer_init_sha256=" + "e"*64,
                 "overlay_available_kib=40000", "mem_available_kib=500000",
                 "pkg=usteer-ng-0.0.1-r1", "world_target=usteer",
                 "pkg=luci-app-usteer-1-r1"]
        lines += ["pkg=" + d + "-1" for d in sorted(target.DEPS)]
        lines += ["soname=" + n + ":present" for n in sorted(target.SONAMES)]
        lines += ["END_W6X_R24_READONLY_INVENTORY_V2"]
        inv.write_text("\n".join(lines) + "\n")
        observed = evaluate(artifact, bundle, fp, apk, inv)
        require(observed["target_observations"]["claimed_firmware_architecture_match"] is True
                and observed["target_observations"]["full_target_package_database_captured"] is False
                and "targeted_world_constraints" not in observed["target_observations"]
                and observed["installation_authorized"] is False, "matching inventory must remain partial")
        results.append("PASS matching synthetic inventory remains blocked and world subset omitted")
        inv.write_text("\n".join(lines[:-1] + ["installation_authorized=true", lines[-1]]) + "\n")
        try:
            evaluate(artifact, bundle, fp, apk, inv)
        except ValueError:
            results.append("PASS invalid inventory rejected")
        else:
            raise RuntimeError("invalid inventory accepted")
        (evidence / "positive.json").write_text(json.dumps(good, indent=2))

        def negative(label, replacement, expected):
            path = bundle / "signed" / names[1]
            path.write_bytes(replacement)
            sign_manifest()
            require(verify(bundle, fp)["manifest_identity"] == "PASS", "negative must pass manifest identity")
            try:
                check(bundle, fp, apk)
            except ValueError as exc:
                require(expected in str(exc), f"unexpected rejection {exc}")
                results.append("PASS " + label)
            else:
                raise RuntimeError("invalid signed bundle accepted")
            finally:
                path.write_bytes(signed[names[1]])
                sign_manifest()

        negative("signed manifest with truncated APK rejected by SDK", signed[names[1]][:len(signed[names[1]])//2], "SDK APK")
        negative("signed manifest with wrong valid APK rejected by payload comparison", signed[names[0]], "payload or modes differ")
        require(check(bundle, fp, apk)["bundle_preflight"] == "PASS", "restored bundle positive control")
        results.append("PASS restored original signed bundle")
        # G3 host staging uses the exact real signed distribution and the
        # accepted offline checker. No router or persistent lab signer.
        stage_parent = root / "stages"
        stage_parent.mkdir(mode=0o700)
        dest = stage_parent / "candidate"
        def cli(*args, expected=0):
            result = subprocess.run([sys.executable, str(CLI), *map(str, args)], capture_output=True, text=True, timeout=180)
            require(result.returncode == expected, f"unexpected CLI return code {result.returncode}: {result.stderr}")
            return json.loads(result.stdout)

        flags = ("--expected-fingerprint", fp, "--sdk-apk", apk)
        checked_cli = cli("check", artifact, bundle, *flags)
        require(checked_cli["state"] == "OFFLINE_CHECKED" and checked_cli["installation_authorized"] is False, "CLI check scope")
        staged_cli = cli("stage", artifact, bundle, dest, *flags)
        staged = json.loads((dest / "host-stage.json").read_text())
        require(staged_cli["state"] == staged["state"] and staged_cli["files_sha256"] == staged["files_sha256"], "CLI stage scope")
        require(staged["state"] == "HOST_STAGED" and staged["installation_authorized"] is False
                and staged["target_staging"] == "NOT_PERFORMED", "host stage scope")
        require(json.loads((dest / "host-stage.json").read_text()) == staged, "persistent completion record")
        for relative, _ in FILES:
            require(digest((dest / relative).read_bytes()) == staged["files_sha256"][relative],
                    "staged digest mismatch")
            require(stat.S_IMODE((dest / relative).stat().st_mode) == 0o600, "stage file mode")
        for d in (dest, dest / "original", dest / "signed"):
            require(stat.S_IMODE(d.stat().st_mode) == 0o700, "stage directory mode")
        results.append("PASS private persistent host stage, both APKs and manifest, no authorization")
        try:
            stage(artifact, bundle, fp, apk, dest)
        except FileExistsError:
            require(json.loads((dest / "host-stage.json").read_text()) == staged, "existing stage altered")
            results.append("PASS existing stage refused without modification")
        else:
            raise RuntimeError("stage overwrite accepted")
        rejected = stage_parent / "rejected"
        try:
            stage(artifact, bundle, "0"*64, apk, rejected)
        except ValueError:
            require(not rejected.exists(), "failed stage left a completion record")
            results.append("PASS wrong independent fingerprint rejected, no completed stage")
        else:
            raise RuntimeError("wrong fingerprint accepted")
        # Prove source changes do not alter the completed stage.
        source_file = bundle / "signed" / names[1]
        source_file.write_bytes(b"changed after staging")
        require(check(dest, fp, apk)["bundle_preflight"] == "PASS", "stage depends on source")
        results.append("PASS staged snapshot remains independently verifiable after source changes")
        verified = cli("status", artifact, dest, *flags)
        require(verified["state"] == "HOST_STAGED" and verified["host_stage_verified"] is True
                and verified["installation_authorized"] is False, "CLI status scope")
        require(cli("status", artifact, dest, "--expected-fingerprint", "0"*64, "--sdk-apk", apk, expected=1)["state"] == "BLOCKED",
                "CLI status wrong independent fingerprint")
        for command in ("apply", "confirm", "recover"):
            require(cli(command, expected=3)["installation_authorized"] is False, "production mutation must remain blocked")
        results.append("PASS unified CLI check/stage/status and physical operation refusal")
        # Change bytes and forge the local receipt; independent trust must still reject.
        staged_file = dest / "signed" / names[1]
        original_staged = staged_file.read_bytes()
        staged_file.write_bytes(b"tampered staged bytes")
        forged = json.loads((dest / "host-stage.json").read_text())
        forged["files_sha256"]["signed/" + names[1]] = digest(staged_file.read_bytes())
        (dest / "host-stage.json").write_text(json.dumps(forged))
        require(cli("status", artifact, dest, *flags, expected=1)["state"] == "BLOCKED",
                "forged receipt accepted")
        staged_file.write_bytes(original_staged)
        (dest / "host-stage.json").write_text(json.dumps(staged))
        require(cli("status", artifact, dest, *flags)["host_stage_verified"] is True, "restored stage rejected")
        results.append("PASS forged local receipt cannot override independent signed bundle verification")
        (evidence / "host-stage.json").write_text(json.dumps(staged, indent=2))
        for result in results:
            print(result)
        (evidence / "results.txt").write_text("\n".join(results) + "\n")
        (evidence / "status.txt").write_text("status=PASS_EPHEMERAL_REAL_ARTIFACTS\nrelease_status=BLOCKED\ninstallation_authorized=false\n")


if __name__ == "__main__":
    main()
