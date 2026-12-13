#!/usr/bin/env bash
# Native build-only laboratory; no daemon execution, RF or production APK.
set -Eeuo pipefail
repo="$(git rev-parse --show-toplevel)"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
prefix="$work/prefix"
mkdir -p "$prefix"
git -C "$repo" merge-base --is-ancestor 35c9543293e2bd028c979664d9f889d96fbff8b8 HEAD
test "$(git -C "$repo" rev-parse 35c9543293e2bd028c979664d9f889d96fbff8b8^{tree})" = 58de7a95cef47fbdf462126e2bf5476fa66c1ee8
git -C "$repo" rev-parse HEAD HEAD^{tree}
fetch_pin() {
    local name="$1" pin="$2"
    git init -q "$work/$name"
    git -C "$work/$name" fetch --no-tags --depth=1 "https://github.com/openwrt/$name.git" "$pin"
    git -C "$work/$name" checkout --detach FETCH_HEAD
    test "$(git -C "$work/$name" rev-parse HEAD)" = "$pin"
}
fetch_pin libubox 7dd127841e82eb1cfb61185da37dde7b9bd9ba6d
fetch_pin ubus 24864e7840b3a02a9ef76284a373f6b2f00b8a9b
cmake -S "$work/libubox" -B "$work/libubox-build" -DCMAKE_INSTALL_PREFIX="$prefix" -DBUILD_LUA=OFF -DBUILD_EXAMPLES=OFF -DABIVERSION=20260213
cmake --build "$work/libubox-build" -j2
cmake --install "$work/libubox-build"
export LD_LIBRARY_PATH="$prefix/lib"
cmake -S "$work/ubus" -B "$work/ubus-build" -DCMAKE_PREFIX_PATH="$prefix" -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_INSTALL_RPATH="$prefix/lib" -DBUILD_LUA=OFF -DBUILD_EXAMPLES=OFF -DABIVERSION=20251202
cmake --build "$work/ubus-build" -j2
cmake --install "$work/ubus-build"
build="$work/build"
configure() {
    cmake -S "$repo" -B "$build" -DPKG_CONFIG=/bin/false -DCMAKE_PREFIX_PATH="$prefix" \
        -DCMAKE_C_FLAGS="-I$prefix/include -fsanitize=undefined -fno-sanitize-recover=all" \
        -DCMAKE_EXE_LINKER_FLAGS="-L$prefix/lib -Wl,-rpath,$prefix/lib -fsanitize=undefined" "$@"
}
configure
cmake --build "$build" --target help > "$work/default-targets"
if grep -Fq usteerd-observer-lab "$work/default-targets"; then exit 1; fi
cmake --build "$build" --target usteerd -j2
nm --defined-only "$build/usteerd" > "$work/default-symbols"
if grep -Eq '[[:space:]]obs_' "$work/default-symbols"; then exit 1; fi
cp "$build/usteerd" "$work/default-usteerd"
echo 'PASS default build contains no Observer target or symbols'
configure -DUSTEER_OBSERVER_LAB=ON
cmake --build "$build" -j2
test ! -e "$build/usteerd-observer-lab"
cmp "$work/default-usteerd" "$build/usteerd"
echo 'PASS opt-in does not build lab in ALL or change legacy binary'
cmake --build "$build" --target usteerd-observer-lab -j2
nm --defined-only "$build/usteerd-observer-lab" > "$work/lab-symbols"
for sym in obs_normalize obs_history_begin obs_decide obs_snapshot_init obs_registry_init; do
    grep -Eq "[[:space:]]$sym$" "$work/lab-symbols"
done
cmp "$work/default-usteerd" "$build/usteerd"
if grep -Fq usteerd-observer-lab "$build/cmake_install.cmake"; then exit 1; fi
echo 'PASS distinct lab links Observer core and has no install rule'
sha256sum "$build/usteerd" "$build/usteerd-observer-lab"
echo 'PASS build isolation only; no daemon execution or operational zero-action claim'
