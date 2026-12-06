#!/usr/bin/env bash
# Run on a trusted Linux/WSL workstation; private key never enters the bundle.
set -Eeuo pipefail
umask 077
[ "$#" -eq 6 ] || { echo "Usage: $0 SDK_APK PRIVATE_PEM PUBLIC_PEM BASELINE_ZIP CANDIDATE_ZIP OUTPUT_DIR" >&2; exit 2; }
script_dir="$(cd "$(dirname "$0")" && pwd -P)"
apk="$(realpath "$1")"
private="$(realpath "$2")"
public="$(realpath "$3")"
baseline="$(realpath "$4")"
candidate="$(realpath "$5")"
dest="$(realpath -m "$6")"
test ! -e "$dest"
test -d "$(dirname "$dest")"
printf '%s  %s\n' f16e9319562c480bbbf710ef6aff151a7c94720a60c8e7c71e8f98437b5695d8 "$baseline" | sha256sum -c -
printf '%s  %s\n' 67c05c8fa493d93c134cbc22df6c0f22c26fcfb8ffcc9e38e534120c204b82bb "$candidate" | sha256sum -c -
tmp="$(mktemp -d "$(dirname "$dest")/.usteer-bundle.XXXXXX")"
trap 'rm -rf "$tmp"' EXIT
mkdir "$tmp/baseline" "$tmp/candidate" "$tmp/bundle" "$tmp/keys"
unzip -q "$baseline" -d "$tmp/baseline"
unzip -q "$candidate" -d "$tmp/candidate"
cp "$public" "$tmp/keys/usteer-smart.pem"
cp "$public" "$tmp/bundle/key.pem"
for v in baseline candidate; do
    file="$(find "$tmp/$v" -type f -name 'usteer-ng-*.apk')"
    test -f "$file"
    if [ "$v" = baseline ]; then
        printf '%s  %s\n' bfb4a9e64ae769dad1ca0ba934eacc128a860528294e4e5a1b472ea59131549c "$file" | sha256sum -c -
    fi
    bash "$script_dir/sign-local.sh" "$apk" "$private" "$public" "$file" "$tmp/bundle/$v.apk"
    mkdir "$tmp/$v-extract"
    "$apk" --keys-dir "$tmp/keys" extract --destination "$tmp/$v-extract" "$tmp/bundle/$v.apk"
    sha256sum "$tmp/$v-extract/sbin/usteerd" | awk '{print $1}' > "$tmp/bundle/$v.elf"
done
grep -Fx 9cae5d8dcc9e06f5330732c78a73f077363386c8852fcd8a4db70919705561ec "$tmp/bundle/baseline.elf"
(cd "$tmp/bundle" && sha256sum baseline.apk candidate.apk key.pem baseline.elf candidate.elf > SHA256SUMS)
mv "$tmp/bundle" "$dest"
echo 'Bundle manifest digest (keep separately; pass as --prepare argument):'
sha256sum "$dest/SHA256SUMS"
