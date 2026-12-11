#!/bin/bash
# Only disposable keys and copies. Never upload payload image or keys.
set -euo pipefail
[ "$#" -eq 3 ] || [ "$#" -eq 4 ]
APK="$1"; P="$2"; E="$3"
umask 077
W="$(mktemp -d)"
trap 'rm -rf "$W"' EXIT
mkdir -p "$P"/{trust,wrong,empty,original,truncated}
openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:3072 -out "$W/lab-private.pem" 2>"$W/keygen.log"
openssl pkey -in "$W/lab-private.pem" -pubout -out "$P/trust/lab-public.pem"
openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:3072 -out "$W/wrong-private.pem" 2>"$W/wrong.log"
openssl pkey -in "$W/wrong-private.pem" -pubout -out "$P/wrong/wrong-public.pem"
openssl pkey -pubin -in "$P/trust/lab-public.pem" -outform DER | sha256sum >"$E/lab-public-fingerprint.txt"
for name in usteer-ng-0.0.1-r1.apk usteer-ng-0.2.0-r24.apk; do
  cp "$P/$name" "$P/original/$name"
  "$APK" --allow-untrusted adbsign --sign-key "$W/lab-private.pem" "$P/$name"
  "$APK" --keys-dir "$P/trust" --no-network verify "$P/$name"
  if cmp -s "$P/original/$name" "$P/$name"; then exit 1; fi
  bytes="$(wc -c <"$P/$name")"
  head -c "$((bytes / 2))" "$P/$name" >"$P/truncated/$name"
  mkdir "$W/before" "$W/after"
  (cd "$W/before"; "$APK" --no-network --allow-untrusted extract "$P/original/$name")
  (cd "$W/after"; "$APK" --no-network --keys-dir "$P/trust" extract "$P/$name")
  diff -r --no-dereference "$W/before" "$W/after"
  (cd "$W/before"; find . -printf '%P %y %m\n' | sort) >"$W/before-modes"
  (cd "$W/after"; find . -printf '%P %y %m\n' | sort) >"$W/after-modes"
  cmp "$W/before-modes" "$W/after-modes"
  rm -rf "$W/before" "$W/after"
  echo "PASS HOST_SIGNED_PAYLOAD_EQUIVALENT $name"
done
(cd "$P"; sha256sum ./*.apk original/*.apk truncated/*.apk trust/*.pem wrong/*.pem >signed-inputs.sha256)
cp "$P/signed-inputs.sha256" "$E/"

# Optional unified-interface lab path: the same ephemeral signer authenticates
# the manifest before private-key destruction. No private key or payload archive.
if [ "$#" -eq 4 ]; then
  artifact="$4"
  scripts="$(cd "$(dirname "$0")/../r24-release-manifest" && pwd)"
  B="$W/bundle"
  mkdir -p "$B"/{original,signed}
  cp "$P/original/"*.apk "$B/original/"
  cp "$P/"*.apk "$B/signed/"
  cp "$P/trust/lab-public.pem" "$B/public.pem"
  PYTHONPATH="$scripts" python3 - "$B" <<'PY'
import json, sys
from pathlib import Path
from verify_manifest import COMMIT, TREE, ORIGINALS, digest
b = Path(sys.argv[1])
m = {"schema": 1, "commit": COMMIT, "tree": TREE, "arch": "aarch64_cortex-a53",
     "packages": {name: {"original_sha256": original,
                         "signed_sha256": digest((b/"signed"/name).read_bytes())}
                  for name, original in ORIGINALS.items()}}
(b/"manifest.json").write_text(json.dumps(m, sort_keys=True))
PY
  openssl dgst -sha256 -sign "$W/lab-private.pem" -out "$B/manifest.sig" "$B/manifest.json"
  fp="$(awk '{print $1}' "$E/lab-public-fingerprint.txt")"
  python3 "$scripts/installer.py" stage "$artifact" "$B" "$W/staged" --expected-fingerprint "$fp" --sdk-apk "$APK" >"$E/host-interface-stage.json"
  python3 "$scripts/installer.py" status "$artifact" "$W/staged" --expected-fingerprint "$fp" --sdk-apk "$APK" >"$E/host-interface-status.json"
  PYTHONPATH="$scripts" python3 - "$E/host-interface-status.json" "$P" <<'PY'
import json, sys
from pathlib import Path
from verify_manifest import ORIGINALS, digest
r = json.loads(Path(sys.argv[1]).read_text())
p = Path(sys.argv[2])
assert r["state"] == "HOST_STAGED" and r["host_stage_verified"] is True
assert r["installation_authorized"] is False
lines = []
for name in [*ORIGINALS, "trust/lab-public.pem"]:
    key = "public.pem" if name.startswith("trust/") else "signed/" + name
    expected = r["files_sha256"][key]
    assert digest((p/name).read_bytes()) == expected
    lines.append(f"{expected}  {name}\n")
(p/"verified-target.sha256").write_text("".join(lines))
print("PASS verified host stage bound to exact guest transfer bytes")
PY
fi
