#!/usr/bin/env python3
"""Real CI90 APKs, disposable signer, no releases or hardware."""
import hashlib
import json
import subprocess
import sys
import tempfile
from pathlib import Path
from verify_manifest import COMMIT, TREE, ORIGINALS, digest, verify
from bundle_preflight import check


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
        for result in results:
            print(result)
        (evidence / "results.txt").write_text("\n".join(results) + "\n")
        (evidence / "status.txt").write_text("status=PASS_EPHEMERAL_REAL_ARTIFACTS\nrelease_status=BLOCKED\ninstallation_authorized=false\n")


if __name__ == "__main__":
    main()
