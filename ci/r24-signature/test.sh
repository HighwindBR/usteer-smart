#!/bin/bash
# Disposable lab only; no production keys, release assets or router writes.
set -euo pipefail
[ "$#" = 4 ]
APK="$(realpath "$1")"; OLD="$(realpath "$2")"; NEW="$(realpath "$3")"; OUT="$(realpath "$4")"
[ "$(id -u)" != 0 ]
printf '%s  %s\n' 'bfb4a9e64ae769dad1ca0ba934eacc128a860528294e4e5a1b472ea59131549c' "$OLD" '3888e35fe39da151db6f45066afd9c1175163fb73fd798838cb1bf72aec8cd66' "$NEW" | sha256sum -c -
umask 077
W="$(mktemp -d)"
trap 'rm -rf "$W"' EXIT
mkdir -p "$W"/{trust,wrong,empty,original,signed,extract-before,extract-after}
# Ephemeral key pairs. Never print, commit, cache, or upload private keys.
openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:3072 -out "$W/lab-private.pem" 2>"$W/keygen.log"
openssl pkey -in "$W/lab-private.pem" -pubout -out "$W/trust/lab-public.pem"
openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:3072 -out "$W/wrong-private.pem" 2>"$W/wrong-keygen.log"
openssl pkey -in "$W/wrong-private.pem" -pubout -out "$W/wrong/wrong-public.pem"
openssl pkey -pubin -in "$W/trust/lab-public.pem" -outform DER | sha256sum >"$OUT/lab-public-fingerprint.txt"
"$APK" --version | tee "$OUT/apk-version.txt"
verify() { "$APK" --keys-dir "$1" --no-network verify "$2"; }
reject() {
  local keys="$1" pkg="$2" label="$3"
  local rc=0
  verify "$keys" "$pkg" >"$OUT/$label.log" 2>&1 || rc=$?
  [ "$rc" -ne 0 ] || { echo "FAIL accepted $label"; exit 1; }
  printf 'PASS rejection %s rc=%s\n' "$label" "$rc" | tee -a "$OUT/results.txt"
}
: >"$OUT/results.txt"
for ref in "$OLD" "$NEW"; do
  name="$(basename "$ref")"
  version="${name%.apk}"
  before="$W/extract-before/$version"; after="$W/extract-after/$version"
  mkdir -p "$before" "$after"
  cp "$ref" "$W/original/$name"
  cp "$ref" "$W/signed/$name"
  reject "$W/empty" "$W/original/$name" "$version-original-no-trust"
  # adbsign operates only on a copy; the unsigned source hash is pinned above.
  "$APK" --allow-untrusted adbsign --sign-key "$W/lab-private.pem" "$W/signed/$name" >"$OUT/$version-sign.log" 2>&1
  verify "$W/trust" "$W/signed/$name" >"$OUT/$version-trusted.log" 2>&1
  printf 'PASS trusted %s\n' "$version" | tee -a "$OUT/results.txt"
  if cmp -s "$ref" "$W/signed/$name"; then echo 'FAIL signing did not change artifact'; exit 1; fi
  reject "$W/wrong" "$W/signed/$name" "$version-wrong-key"
  reject "$W/empty" "$W/signed/$name" "$version-no-key"
  # A signed but truncated package must fail verification.
  bytes="$(wc -c <"$W/signed/$name")"
  head -c "$((bytes / 2))" "$W/signed/$name" >"$W/truncated.apk"
  reject "$W/trust" "$W/truncated.apk" "$version-truncated"
  # Compare actual extracted payload; original extraction is lab-only.
  (cd "$before"; "$APK" --no-network --allow-untrusted extract "$ref") >"$OUT/$version-extract-original.log" 2>&1
  (cd "$after"; "$APK" --no-network --keys-dir "$W/trust" extract "$W/signed/$name") >"$OUT/$version-extract-signed.log" 2>&1
  diff -r --no-dereference "$before" "$after" >"$OUT/$version-payload-diff.txt"
  (cd "$before"; find . -printf '%P %y %m\n' | sort) >"$W/before-modes"
  (cd "$after"; find . -printf '%P %y %m\n' | sort) >"$W/after-modes"
  cmp "$W/before-modes" "$W/after-modes"
  printf 'PASS payload and modes preserved %s\n' "$version" | tee -a "$OUT/results.txt"
  sha256sum "$ref" "$W/signed/$name" >>"$OUT/artifact-hashes.txt"
done
printf '%s\n' 'status=PASS_EPHEMERAL_LAB_ONLY' 'release_status=BLOCKED' 'production_signing_key=false' 'installation_authorized=false' >"$OUT/status.txt"
