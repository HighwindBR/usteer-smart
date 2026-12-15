#!/usr/bin/env bash
set -Eeuo pipefail
repo="$(git rev-parse --show-toplevel)"
out="$repo/topology-readonly-evidence"
mkdir "$out"
work="$(mktemp -d)"
trap 'sudo rm -rf "$work"' EXIT
r24=35c9543293e2bd028c979664d9f889d96fbff8b8
test "$(git -C "$repo" rev-parse HEAD)" = "$GITHUB_SHA"
test "$(git -C "$repo" rev-parse "$r24^{tree}")" = 58de7a95cef47fbdf462126e2bf5476fa66c1ee8
test "$(git -C "$repo" merge-base "$r24" HEAD)" = "$r24"
{ git -C "$repo" rev-parse HEAD HEAD^{tree} "$r24"; uname -a; cc --version; python3 --version; dpkg-query -W build-essential cmake libjson-c-dev python3; } > "$out/environment.txt"
prefix="$work/prefix"
mkdir "$prefix"
fetch_pin() {
    local name="$1" pin="$2"
    git init -q "$work/$name"
    git -C "$work/$name" fetch --no-tags --depth=1 "https://github.com/openwrt/$name.git" "$pin"
    git -C "$work/$name" checkout --detach FETCH_HEAD
    test "$(git -C "$work/$name" rev-parse HEAD)" = "$pin"
    printf '%s %s\n' "$name" "$pin" >> "$out/environment.txt"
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
cc -std=gnu99 -Wall -Wextra -Werror -Os -I"$prefix/include" \
    "$repo/lab/topology-readonly/topology.c" -L"$prefix/lib" -Wl,-rpath,"$prefix/lib" -lubus -lubox -o "$work/topology"
sudo env HOST_NETNS="$(readlink /proc/self/ns/net)" unshare --net -- bash -s -- "$work" "$repo" "$out" <<'INNER' | tee "$out/results.txt"
set -Eeuo pipefail
test "$(readlink /proc/self/ns/net)" != "$HOST_NETNS"
test "$(ip -o link show | wc -l)" -eq 1
ip link set lo up
test -z "$(ip route show default)"
test -z "$(ip -6 route show default)"
timeout 45s python3 -u "$2/lab/topology-readonly/run.py" "$1" "$3"
INNER
test "$(grep -c '^Z PASS ' "$out/results.txt")" -eq 6
