#!/usr/bin/env bash
# Caller supplies their own key. This helper never changes the input APK.
set -Eeuo pipefail
umask 077
if [ "$#" -ne 5 ]; then
    echo "Usage: sign-local.sh SDK_APK PRIVATE_PEM PUBLIC_PEM INPUT_APK OUTPUT_APK" >&2
    exit 2
fi
apk="$(realpath "$1")"
private="$(realpath "$2")"
public="$(realpath "$3")"
input="$(realpath "$4")"
output="$(realpath -m "$5")"
test -x "$apk"
test -f "$private" && test -f "$public" && test -f "$input"
test ! -e "$output"
test "$input" != "$output"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
mkdir "$tmp/keys"
openssl pkey -in "$private" -pubout -outform DER > "$tmp/private.der"
openssl pkey -pubin -in "$public" -pubout -outform DER > "$tmp/public.der"
cmp "$tmp/private.der" "$tmp/public.der"
cp "$public" "$tmp/keys/usteer-smart.pem"
cp "$input" "$tmp/signed.apk"
"$apk" --allow-untrusted adbsign --sign-key "$private" --reset-signatures "$tmp/signed.apk"
"$apk" --keys-dir "$tmp/keys" verify "$tmp/signed.apk"
"$apk" --keys-dir "$tmp/keys" mkndx --output "$tmp/Packages.adb" "$tmp/signed.apk"
cp "$tmp/signed.apk" "$output"
sha256sum "$output"
