#!/usr/bin/env bash
# SDK ABI/stack laboratory with isolated ARM user-mode replay; no install or physical execution.
set -Eeuo pipefail
repo="$(git rev-parse --show-toplevel)"
out="$repo/observer-arm-evidence"
mkdir "$out"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
trap 'rc=$?; printf "ERROR line %s rc=%s: %s\n" "$LINENO" "$rc" "$BASH_COMMAND" >&2' ERR
r24=35c9543293e2bd028c979664d9f889d96fbff8b8
test "$(git -C "$repo" rev-parse HEAD)" = "${GITHUB_SHA:?}"
test "$(git -C "$repo" rev-parse "$r24^{tree}")" = 58de7a95cef47fbdf462126e2bf5476fa66c1ee8
git -C "$repo" merge-base --is-ancestor "$r24" HEAD
git -C "$repo" rev-parse HEAD HEAD^{tree} "$r24" "$r24^{tree}" | tee "$out/source-identities.txt"
mkdir "$work/current" "$work/reference" "$work/sdk"
git -C "$repo" archive HEAD | tar -x -C "$work/current"
git -C "$repo" archive "$r24" | tar -x -C "$work/reference"
cd "$work"
url=https://downloads.openwrt.org/releases/25.12.6/targets/mediatek/filogic
sdkname=openwrt-sdk-25.12.6-mediatek-filogic_gcc-14.3.0_musl.Linux-x86_64.tar.zst
curl --fail --location --retry 3 "$url/$sdkname" -o "$sdkname"
printf '%s  %s\n' '1c04ac47bdfc361d6aab299eb520d570e368013dedcb8d29cf39dc7168ae642e' "$sdkname" | sha256sum -c - | tee "$out/sdk-checksum.txt"
curl --fail --location --retry 3 "$url/feeds.buildinfo" -o feeds.buildinfo
printf '%s  %s\n' '037f68494e8cf059f7cb49dbce7e0f73a3da4db1e73b2b8b7477ff2d2676f40b' feeds.buildinfo | sha256sum -c - | tee "$out/feeds-checksum.txt"
tar --zstd -xf "$sdkname" -C sdk --strip-components=1
cd sdk
awk '$1 ~ /^src-git/ && ($2 == "base" || $3 == "base") {print}' feeds.conf.default > feeds.conf
test "$(wc -l < feeds.conf)" -eq 1
cat "$work/feeds.buildinfo" >> feeds.conf
./scripts/feeds update base packages
test "$(git -C feeds/base rev-parse HEAD)" = 64900e756efa667774214f9c6b17c113222e01f7
test "$(git -C feeds/packages rev-parse HEAD)" = 093d551675b1119a06ef224d419905e8d6b2af1a
{ git -C feeds/base rev-parse HEAD; git -C feeds/packages rev-parse HEAD; } | tee "$out/feed-identities.txt"
./scripts/feeds install -p base libpcap libubox libubus libblobmsg-json libnl-tiny libjson-c
# SDK only compiles/stages the pinned dependency recipes. No usteer package
# directory or package compile target is created, selected or invoked.
# Fresh SDK archives need not contain .config (same as frozen r24 setup).
touch .config
for pkg in libpcap libubox libubus libblobmsg-json libnl-tiny libjson-c; do
    sed -i "/^CONFIG_PACKAGE_$pkg=/d; /^# CONFIG_PACKAGE_$pkg is not set$/d" .config
    printf '\nCONFIG_PACKAGE_%s=m\n' "$pkg" >> .config
done
make defconfig 2>&1 | tee "$out/defconfig.txt"
for pkg in libpcap libubox libubus libblobmsg-json libnl-tiny libjson-c; do
    grep -Eq "^CONFIG_PACKAGE_$pkg=[my]$" .config
done
targets=()
for recipe in libpcap libjson-c libubox ubus libnl-tiny; do
    test -f "package/feeds/base/$recipe/Makefile"
    targets+=("package/feeds/base/$recipe/compile")
done
make -j2 "${targets[@]}" V=s 2>&1 | tee "$out/dependencies.txt"
sdk="$PWD"
target="$sdk/staging_dir/target-aarch64_cortex-a53_musl"
toolchain="$sdk/staging_dir/toolchain-aarch64_cortex-a53_gcc-14.3.0_musl"
test -d "$target/usr/include" && test -d "$target/usr/lib" && test -d "$toolchain/bin"
export STAGING_DIR="$target"
export PATH="$toolchain/bin:$sdk/staging_dir/host/bin:$PATH"
cc="$toolchain/bin/aarch64-openwrt-linux-musl-gcc"
if [ ! -x "$cc" ]; then cc="$toolchain/bin/aarch64-openwrt-linux-gcc"; fi
test -x "$cc"
test "$("$cc" -dumpmachine)" = aarch64-openwrt-linux-musl
test "$("$cc" -dumpfullversion)" = 14.3.0
"$cc" --version | tee "$out/compiler.txt"
"$cc" -print-search-dirs >> "$out/compiler.txt"
for header in libubus.h libubox/blobmsg.h pcap/pcap.h libnl-tiny/netlink/netlink.h; do
    test -f "$target/usr/include/$header"
done
for lib in ubox ubus blobmsg_json json-c nl-tiny; do
    test -e "$target/usr/lib/lib$lib.so"
done
configure() {
    local source="$1" build="$2" opt="$3"
    cmake -S "$source" -B "$build" -G 'Unix Makefiles' \
        -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=aarch64 \
        -DCMAKE_C_COMPILER="$cc" -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_FIND_ROOT_PATH="$target/usr;$toolchain" \
        -DCMAKE_FIND_ROOT_PATH_MODE_PROGRAM=NEVER \
        -DCMAKE_FIND_ROOT_PATH_MODE_LIBRARY=ONLY \
        -DCMAKE_FIND_ROOT_PATH_MODE_INCLUDE=ONLY \
        -DCMAKE_FIND_ROOT_PATH_MODE_PACKAGE=ONLY \
        -DCMAKE_FIND_USE_PACKAGE_REGISTRY=FALSE \
        -DCMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY=FALSE \
        -DCMAKE_SKIP_RPATH=TRUE -DCMAKE_EXPORT_COMPILE_COMMANDS=ON \
        -DCMAKE_C_FLAGS="-Os -pipe -mcpu=cortex-a53 -fPIE -fstack-protector-strong -fstack-usage -I$target/usr/include" \
        -DCMAKE_EXE_LINKER_FLAGS="-pie -Wl,-z,relro,-z,now -L$target/usr/lib -Wl,-rpath-link,$target/usr/lib" \
        -Dlibjson="$target/usr/lib/libjson-c.so" \
        -DNL_CFLAGS="-I$target/usr/include/libnl-tiny" -DNL_LIBS="-lnl-tiny" \
        -DUSTEER_OBSERVER_LAB="$opt"
}
ref="$work/ref-build"
build="$work/build"
configure "$work/reference" "$ref" OFF
cmake --build "$ref" --target usteerd -j2
configure "$work/current" "$build" OFF
cmake --build "$build" --target help > "$out/default-targets.txt"
if grep -Fq usteerd-observer-lab "$out/default-targets.txt"; then exit 1; fi
cmake --build "$build" --target usteerd -j2
cp "$build/usteerd" "$work/default-usteerd"
configure "$work/current" "$build" ON
cmake --build "$build" --target all -j2
test ! -e "$build/usteerd-observer-lab"
cmp "$work/default-usteerd" "$build/usteerd"
cmake --build "$build" --target usteerd-observer-lab -j2
cmp "$work/default-usteerd" "$build/usteerd"
if grep -Fq usteerd-observer-lab "$build/cmake_install.cmake"; then exit 1; fi
echo 'PASS ARM opt-in excludes lab from ALL and install rules, default ELF unchanged'
# Compare full dynamic ABI and symbol evidence before isolated emulation.
for label in r24 default lab; do
    case "$label" in
        r24) binary="$ref/usteerd";;
        default) binary="$build/usteerd";;
        lab) binary="$build/usteerd-observer-lab";;
    esac
    readelf -h -l -d -W "$binary" > "$out/$label-elf.txt"
    readelf -Ws "$binary" > "$out/$label-symbols.txt"
    nm --defined-only "$binary" > "$out/$label-defined.txt"
    nm -D --undefined-only "$binary" > "$out/$label-imports.txt"
    size "$binary" > "$out/$label-size.txt"
    sha256sum "$binary" > "$out/$label-sha256.txt"
    case "$label" in
        r24) objects="$ref/CMakeFiles/usteerd.dir";;
        default) objects="$build/CMakeFiles/usteerd.dir";;
        lab) objects="$build/CMakeFiles/usteerd-observer-lab.dir";;
    esac
    find "$objects" -type f -name '*.su' -print0 | sort -z | xargs -0 -r cat > "$out/$label-stack-frames.txt"
    test -s "$out/$label-stack-frames.txt"
    objdump_target="$("$cc" -print-prog-name=objdump)"
    "$objdump_target" -d "$binary" > "$out/$label-disassembly.txt"
    python3 "$work/current/ci/w6x-observer/stack-report.py" "$out/$label-stack-frames.txt" \
        "$out/$label-disassembly.txt" > "$out/$label-stack-chains.txt"
    cat "$out/$label-stack-chains.txt"
    grep -Eq 'Class:[[:space:]]+ELF64' "$out/$label-elf.txt"
    grep -Eq 'Machine:[[:space:]]+AArch64' "$out/$label-elf.txt"
    grep -Eq 'Type:[[:space:]]+DYN' "$out/$label-elf.txt"
    grep -Fq '/lib/ld-musl-aarch64.so.1' "$out/$label-elf.txt"
    if grep -Eq '\((RPATH|RUNPATH)\)' "$out/$label-elf.txt"; then exit 1; fi
    grep -Eq '[[:space:]]nl80211_init_node$' "$out/$label-defined.txt"
    sed -n 's/.*(NEEDED).*\[\([^]]*\)\].*/\1/p' "$out/$label-elf.txt" | LC_ALL=C sort > "$out/$label-needed.txt"
    printf 'ARM ABI %s\n' "$label"
    cat "$out/$label-needed.txt" "$out/$label-size.txt" "$out/$label-sha256.txt"
done
cmp "$out/r24-needed.txt" "$out/default-needed.txt"
cmp "$out/r24-needed.txt" "$out/lab-needed.txt"
printf '%s\n' libubox.so.20260213 libubus.so.20251202 libblobmsg_json.so.20260213 libjson-c.so.5 libnl-tiny.so.1 libc.so | LC_ALL=C sort > "$work/expected-direct"
# Direct CMake linking is not the packaged r24 build; libgcc_s may differ
# from the package's flags. No extra shared library is accepted.
grep -Fxv 'libgcc_s.so.1' "$out/r24-needed.txt" > "$work/actual-direct"
cmp "$work/expected-direct" "$work/actual-direct"
for label in r24 default; do
    if grep -Eq '[[:space:]]obs_' "$out/$label-defined.txt"; then exit 1; fi
done
for sym in obs_normalize obs_history_begin obs_decide obs_snapshot_init obs_registry_init obs_runtime_owner_start obs_lease_coord_tick; do
    grep -Eq "[[:space:]]$sym$" "$out/lab-defined.txt"
done
if grep -Eq '[[:space:]](obs_(fixture|test|startup|wire)_[[:alnum:]_]+|obs_(lease_gate|lease_coord)_commit_synthetic_uninterrupted|beacon_fixture_init)$' "$out/lab-defined.txt"; then exit 1; fi
echo 'PASS ARM ELF64 AArch64 musl PIE, nl80211 present, matching pinned SONAMEs and isolated Observer symbols'
# The SDK can produce dependency APKs, but never an usteer or Observer APK.
test -z "$(find "$sdk/bin" -type f \( -iname '*usteer*.apk' -o -iname '*observer*.apk' \) -print -quit)"
echo 'PASS no Observer or usteer package generated'
# Dynamic guest loader resolution and pure core replay only; never enter the
# daemon main or connect guest networking. Staged SDK libraries, not W6x files.
qroot="$work/qemu-root"
mkdir -p "$qroot/lib" "$qroot/usr/lib"
libc="$("$cc" -print-file-name=libc.so)"
libgcc="$("$cc" -print-file-name=libgcc_s.so.1)"
test -f "$libc" && test -f "$libgcc"
readelf -h "$libc" | grep -Eq 'Machine:[[:space:]]+AArch64'
cp -L "$libc" "$qroot/lib/ld-musl-aarch64.so.1"
chmod 755 "$qroot/lib/ld-musl-aarch64.so.1"
ln -s ld-musl-aarch64.so.1 "$qroot/lib/libc.so"
cp -L "$libgcc" "$qroot/lib/libgcc_s.so.1"
while read -r soname; do
    case "$soname" in libc.so|libgcc_s.so.1) continue;; esac
    test -f "$target/usr/lib/$soname"
    cp -L "$target/usr/lib/$soname" "$qroot/usr/lib/$soname"
done < "$out/r24-needed.txt"
qemu-aarch64 --version | tee "$out/qemu-version.txt"
find "$qroot" -type f -print0 | sort -z | xargs -0 sha256sum > "$out/qemu-library-sha256.txt"
for label in r24 default lab; do
    case "$label" in
        r24) binary="$ref/usteerd";;
        default) binary="$build/usteerd";;
        lab) binary="$build/usteerd-observer-lab";;
    esac
    sudo unshare --net -- timeout 60s qemu-aarch64 -cpu cortex-a53 -L "$qroot" \
        -E LD_LIBRARY_PATH=/lib:/usr/lib "$qroot/lib/ld-musl-aarch64.so.1" --list "$binary" \
        > "$out/$label-qemu-loader.txt" 2>&1
    cat "$out/$label-qemu-loader.txt"
    while read -r soname; do grep -Fq "$soname" "$out/$label-qemu-loader.txt" || \
        { test "$soname" = libc.so && grep -Fq ld-musl-aarch64.so.1 "$out/$label-qemu-loader.txt"; }; done < "$out/$label-needed.txt"
done
echo 'PASS isolated ARM musl loader resolves staged dependencies (no daemon main)'
cd "$work/current"
"$cc" -std=c99 -Wall -Wextra -Werror -Wconversion -Wshadow -pedantic -Os -mcpu=cortex-a53 \
    -fPIE -pie -fstack-protector-strong \
    observer/normalize.c observer/discovery.c observer/completed.c observer/continuity.c observer/assembly.c \
    observer/registry.c observer/lease_gate.c observer/history.c observer/candidates.c observer/decision.c \
    observer/snapshot.c observer/coordinator.c observer/lease_coordinator.c tests/observer_replay_tape.c \
    -o "$work/arm-replay"
readelf -h -l -d -W "$work/arm-replay" > "$out/replay-arm-elf.txt"
sha256sum "$work/arm-replay" > "$out/replay-arm-sha256.txt"
sudo unshare --net -- timeout 120s qemu-aarch64 -cpu cortex-a53 -L "$qroot" \
    -E LD_LIBRARY_PATH=/lib:/usr/lib "$work/arm-replay" | tee "$out/replay-arm-qemu.txt"
test "$(grep -c '^PASS ' "$out/replay-arm-qemu.txt")" -eq 4
echo 'PASS isolated ARM execution of existing synthetic replay tape, not daemon runtime'
printf '%s\n' 'LAB ONLY: SDK static analysis and isolated QEMU user-mode replay; no usteer APK, physical execution, daemon main execution or device library compatibility claim' > "$out/scope.txt"
