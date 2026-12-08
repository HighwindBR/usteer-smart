#!/usr/bin/env bash
set -Eeuo pipefail
trap 'rc=$?; printf "ERROR: line %s (exit %s): %s\n" "$LINENO" "$rc" "$BASH_COMMAND" >&2' ERR
repo="$(git rev-parse --show-toplevel)"
base="$(git -C "$repo" rev-parse HEAD)"
url=https://downloads.openwrt.org/releases/25.12.6/targets/mediatek/filogic
sdkname=openwrt-sdk-25.12.6-mediatek-filogic_gcc-14.3.0_musl.Linux-x86_64.tar.zst
work="$(mktemp -d)"
out="$repo/w6x-reliability-output"
mkdir -p "$out"
trap 'rm -rf "$work"' EXIT
git -C "$repo" cat-file -e "$base^{commit}"
git -C "$repo" archive --format=tar "$base" > "$work/source.tar"
sha256sum "$work/source.tar" | sed 's@  .*@  source.tar@' > "$out/source.sha256"
git -C "$repo" rev-parse "$base^{tree}" > "$out/source-tree.txt"
printf '%s\n' "$base" > "$out/source-commit.txt"
git -C "$repo" rev-parse HEAD > "$out/build-commit.txt"
git -C "$repo" --version > "$out/build-environment.txt"
uname -a >> "$out/build-environment.txt"
gcc --version >> "$out/build-environment.txt"
cd "$work"
curl --fail --location --retry 3 "$url/$sdkname" -o "$sdkname"
printf '%s  %s\n' '1c04ac47bdfc361d6aab299eb520d570e368013dedcb8d29cf39dc7168ae642e' "$sdkname" | sha256sum -c -
curl --fail --location --retry 3 "$url/feeds.buildinfo" -o feeds.buildinfo
printf '%s  %s\n' '037f68494e8cf059f7cb49dbce7e0f73a3da4db1e73b2b8b7477ff2d2676f40b' feeds.buildinfo | sha256sum -c -
cp feeds.buildinfo "$out/"
mkdir sdk
tar --zstd -xf "$sdkname" -C sdk --strip-components=1
cd sdk
# The release manifest lists external feeds, but the SDK's own default
# configuration also supplies the pinned OpenWrt base source tree.
awk '$1 ~ /^src-git/ && ($2 == "base" || $3 == "base") {print}' feeds.conf.default > feeds.conf
test "$(wc -l < feeds.conf)" -eq 1
cat "$work/feeds.buildinfo" >> feeds.conf
cp feeds.conf "$out/feeds.conf"
./scripts/feeds update base packages
base_rev="$(git -C feeds/base rev-parse HEAD)"
printf '%s\n' "$base_rev" > "$out/base-feed-commit.txt"
# The SDK release commit follows the displayed firmware revision by one
# release-metadata-only commit. Preserve the exact SDK source pin.
expected_base=64900e756efa667774214f9c6b17c113222e01f7
printf 'SDK base: expected=%s actual=%s\n' "$expected_base" "$base_rev"
test "$base_rev" = "$expected_base"
packages_rev="$(git -C feeds/packages rev-parse HEAD)"
printf 'Packages feed: %s\n' "$packages_rev" | tee "$out/packages-feed-commit.txt"
test "$packages_rev" = 093d551675b1119a06ef224d419905e8d6b2af1a
./scripts/feeds install -p base libpcap libubox libubus libblobmsg-json libnl-tiny libjson-c 2>&1 | tee "$out/feed-install.log"
# Verify the core package recipes are actually available through the SDK.
for recipe in libs/libpcap libs/libubox system/ubus libs/libnl-tiny libs/libjson-c; do
    test -f "feeds/base/$recipe/Makefile"
done
mkdir -p package/usteer-ng/src
cp "$repo/ci/w6x-reliability/Makefile" package/usteer-ng/Makefile
tar -xf "$work/source.tar" -C package/usteer-ng/src
touch .config
sed -i '/^CONFIG_PACKAGE_usteer-ng=/d; /^# CONFIG_PACKAGE_usteer-ng is not set$/d' .config
printf '\nCONFIG_PACKAGE_usteer-ng=m\n' >> .config
make defconfig 2>&1 | tee "$out/defconfig.log"
if grep -E "WARNING:.*package/usteer-ng/Makefile.*does not exist" "$out/defconfig.log"; then
    echo "Missing usteer-ng dependencies in SDK feed metadata" >&2
    exit 1
fi
grep -Fx 'CONFIG_PACKAGE_usteer-ng=m' .config
make -j2 package/usteer-ng/compile V=s 2>&1 | tee "$out/compile.log"
mapfile -t apks < <(find bin -type f -name 'usteer-ng-*.apk' -print)
test "${#apks[@]}" -eq 1
cp "${apks[0]}" "$out/"
# SDK autoremove can delete uninstalled build products; prefer packaged ELF.
binary="$(find build_dir -type f -path '*/usteer-ng-0.2.0/.pkgdir/usteer-ng/sbin/usteerd' -print -quit)"
if [ -z "$binary" ]; then
    binary="$(find build_dir -type f -path '*/usteer-ng-0.2.0/usteerd' -print -quit)"
fi
if [ -z "$binary" ]; then
    binary="$(find staging_dir -type f -path '*/root-mediatek/sbin/usteerd' -print -quit)"
fi
test -n "$binary"
readelf -h -l -d "$binary" > "$out/usteerd-elf.txt"
grep -q AArch64 "$out/usteerd-elf.txt"
grep -q 'ld-musl-aarch64.so.1' "$out/usteerd-elf.txt"
if [ -x staging_dir/host/bin/apk ]; then
    staging_dir/host/bin/apk adbdump "${apks[0]}" > "$out/apk-metadata.txt" 2>&1 || echo 'APK metadata dump unavailable; manual inspection required' >> "$out/apk-metadata.txt"
fi
apk_bin="$(realpath staging_dir/host/bin/apk)"
candidate_pkg="$(realpath "${apks[0]}")"
# Audit A1: inspect actual extracted APK, not the source or staging mode.
# No package installation, hooks, network or host-root writes.
payload="$work/candidate-payload"
mkdir "$payload"
(
    cd "$payload"
    "$apk_bin" --allow-untrusted --no-network extract "$candidate_pkg"
)
for entry in etc/init.d/usteer sbin/usteerd etc/config/usteer; do
    test -f "$payload/$entry"
    test ! -L "$payload/$entry"
done
(
    cd "$payload"
    stat -c '%a %n' etc/init.d/usteer sbin/usteerd etc/config/usteer
) | tee "$out/apk-payload-modes.txt"
test "$(stat -c %a "$payload/etc/init.d/usteer")" = 755
test "$(stat -c %a "$payload/sbin/usteerd")" = 755
test "$(stat -c %a "$payload/etc/config/usteer")" = 644
echo 'PASS: extracted APK init and daemon executable; UCI config non-executable'
cd "$out"
sha256sum ./*.apk > SHA256SUMS
# Unsigned internal-consistency evidence, never a deployment/signature gate.
version="$(awk -F':=' '/^PKG_VERSION:=/{v=$2} /^PKG_RELEASE:=/{r=$2} END{print v "-r" r}' "$repo/ci/w6x-reliability/Makefile")"
python3 "$repo/tools/w6x/rc2-abi-gate.py" capture "$out"
python3 "$repo/tools/w6x/rc2-abi-gate.py" verify "$out"
python3 "$repo/tools/w6x/rc2-artifact-gate.py" capture "$out" --commit "$base" --version "$version"
python3 "$repo/tools/w6x/rc2-artifact-gate.py" verify "$out" --commit "$base" --version "$version"
# The only package swaps are in a newly created scratch root under /tmp.
bash "$repo/tools/w6x/rc2-sandbox-transaction.sh" "$apk_bin" "$candidate_pkg" "$out"

# RC2.18: rebuild original 0.0.1-r1 from pinned source in the same SDK.
old_source=081a655bbcb97964481c593eb461ece6e7823e1e
git -C "$repo" cat-file -e "$old_source^{commit}"
git -C "$repo" archive --format=tar "$old_source" > "$work/reference.tar"
mkdir -p "$out/rc218-old"
printf '%s\n' "$old_source" > "$out/rc218-old/source-commit.txt"
cd "$work/sdk"
make package/usteer-ng/clean V=s > "$out/rc218-old/clean.log" 2>&1
rm -rf package/usteer-ng/src
mkdir package/usteer-ng/src
cp "$repo/ci/w6x/Makefile" package/usteer-ng/Makefile
tar -xf "$work/reference.tar" -C package/usteer-ng/src
make defconfig > "$out/rc218-old/defconfig.log" 2>&1
make -j2 package/usteer-ng/compile V=s > "$out/rc218-old/compile.log" 2>&1
test "$(find bin -type f -name 'usteer-ng-0.0.1-r1.apk' | wc -l)" -eq 1
old_ref="$(find bin -type f -name 'usteer-ng-0.0.1-r1.apk' -print -quit)"
old_apk="$out/rc218-old/usteer-ng-0.0.1-r1.apk"
cp "$old_ref" "$old_apk"
sha256sum "$old_apk" > "$out/rc218-old/apk.sha256"
old_elf="$(find build_dir -type f -path '*/usteer-ng-0.0.1/.pkgdir/usteer-ng/sbin/usteerd' -print -quit)"
if [ -z "$old_elf" ]; then
    old_elf="$(find build_dir -type f -path '*/usteer-ng-0.0.1/usteerd' -print -quit)"
fi
test -f "$old_elf"
sha256sum "$old_elf" > "$out/rc218-old/elf.sha256"
# The intermediate .pkgdir ELF is not necessarily the stripped packaged ELF.
# The reconstructed APK SHA-256 MUST equal the original baseline artifact
# checksum pinned in the user's prior baseline installer.
printf '%s  %s\n' \
  'bfb4a9e64ae769dad1ca0ba934eacc128a860528294e4e5a1b472ea59131549c' \
  "$old_apk" | sha256sum -c -
echo 'PASS: recompiled old reference APK matches original pinned APK hash'
bash "$repo/tools/w6x/rc218-same-name-lab.sh" \
  "$apk_bin" "$old_apk" "$out/usteer-ng-0.2.0-r23.apk" "$out"
