#!/usr/bin/env bash
set -Eeuo pipefail
umask 077
repo="$(git rev-parse --show-toplevel)"
work="$repo/.deployment-work"
out="$repo/w6x-deployment-output"
mkdir -p "$work" "$out"
fetch_artifact() {
    local id="$1" digest="$2" name="$3"
    curl --fail --silent --show-error --location --retry 3 \
        -H "Authorization: Bearer $GH_TOKEN" \
        -H 'Accept: application/vnd.github+json' \
        "https://api.github.com/repos/HighwindBR/usteer-smart/actions/artifacts/$id/zip" \
        -o "$work/$name.zip"
    printf '%s  %s\n' "$digest" "$work/$name.zip" | sha256sum -c -
    mkdir "$work/$name"
    unzip -q "$work/$name.zip" -d "$work/$name"
}
fetch_artifact 15949333923 f16e9319562c480bbbf710ef6aff151a7c94720a60c8e7c71e8f98437b5695d8 baseline
fetch_artifact 15956827879 67c05c8fa493d93c134cbc22df6c0f22c26fcfb8ffcc9e38e534120c204b82bb candidate
unset GH_TOKEN
sdkname=openwrt-sdk-25.12.6-mediatek-filogic_gcc-14.3.0_musl.Linux-x86_64.tar.zst
curl --fail --location --retry 3 \
    "https://downloads.openwrt.org/releases/25.12.6/targets/mediatek/filogic/$sdkname" -o "$work/$sdkname"
printf '%s  %s\n' 1c04ac47bdfc361d6aab299eb520d570e368013dedcb8d29cf39dc7168ae642e "$work/$sdkname" | sha256sum -c -
mkdir "$work/sdk"
tar --zstd -xf "$work/$sdkname" -C "$work/sdk" --strip-components=1
for v in baseline candidate; do
    file="$(find "$work/$v" -type f -name 'usteer-ng-*.apk')"
    test -f "$file"
    cp "$file" "$work/$v.apk"
done
printf '%s  %s\n' bfb4a9e64ae769dad1ca0ba934eacc128a860528294e4e5a1b472ea59131549c "$work/baseline.apk" | sha256sum -c -
(cd "$work" && sha256sum baseline.apk candidate.apk) > "$out/original-apks.sha256"
printf '%s\n' 'baseline artifact=15949333923' 'candidate artifact=15956827879' 'candidate commit=26ea8b04511291970adc99d5c4ca49caad52cd9d' > "$out/provenance.txt"
chmod 755 "$out"
chmod 644 "$out/"*.txt "$out/"*.sha256
