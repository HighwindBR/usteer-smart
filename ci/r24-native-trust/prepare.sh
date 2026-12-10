#!/bin/bash
# Only disposable keys and copies. Never upload payload image or keys.
set -euo pipefail
[ "$#" -eq 3 ]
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
