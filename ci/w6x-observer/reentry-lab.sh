#!/usr/bin/env bash
# Disposable pinned libubus reentry, no daemon or physical access.
set -Eeuo pipefail
repo="$(git rev-parse --show-toplevel)"
out="$repo/observer-reentry-evidence"
mkdir "$out"
work="$(mktemp -d)"
trap 'sudo rm -rf "$work"' EXIT
r24=35c9543293e2bd028c979664d9f889d96fbff8b8
test "$(git -C "$repo" rev-parse HEAD)" = "${GITHUB_SHA:?}"
test "$(git -C "$repo" rev-parse "$r24^{tree}")" = 58de7a95cef47fbdf462126e2bf5476fa66c1ee8
git -C "$repo" merge-base --is-ancestor "$r24" HEAD
{ git -C "$repo" rev-parse HEAD HEAD^{tree} "$r24"; uname -a; lscpu; cc --version; getconf CLK_TCK; } > "$out/environment.txt"
prefix="$work/prefix"
mkdir "$prefix"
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
cc -std=gnu99 -Wall -Wextra -Werror -Os -fno-omit-frame-pointer -fno-optimize-sibling-calls \
    -I"$prefix/include" "$repo/tests/observer_ubus_reentry.c" \
    -L"$prefix/lib" -Wl,-rpath,"$prefix/lib" -lubus -lubox -o "$work/reentry"
sudo env HOST_NETNS="$(readlink /proc/self/ns/net)" unshare --net -- bash -s -- "$work" "$prefix" <<'INNER' | tee "$out/reentry.txt"
set -Eeuo pipefail
work="$1"
prefix="$2"
export LD_LIBRARY_PATH="$prefix/lib"
test "$(readlink /proc/self/ns/net)" != "$HOST_NETNS"
test "$(ip -o link show | wc -l)" -eq 1
ip link set lo up
test -z "$(ip route show default)"
test -z "$(ip -6 route show default)"
mkdir "$work/acl"
sock="$work/ubus.sock"
broker=""
server=""
cleanup() {
    rc=$?
    trap - EXIT
    if [[ -n "$server" ]]; then kill "$server" 2>/dev/null || true; wait "$server" || true; fi
    if [[ -n "$broker" ]]; then kill "$broker" 2>/dev/null || true; wait "$broker" || true; fi
    if [[ "$rc" != 0 ]]; then cat "$work/broker.log" "$work/server.log" 2>/dev/null || true; fi
    exit "$rc"
}
trap cleanup EXIT
"$prefix/sbin/ubusd" -A "$work/acl" -s "$sock" > "$work/broker.log" 2>&1 &
broker=$!
for i in {1..100}; do
    kill -0 "$broker"
    if [[ -S "$sock" ]]; then break; fi
    sleep .05
done
test -S "$sock"
"$work/reentry" "$sock" server > "$work/server.log" 2>&1 &
server=$!
for i in {1..100}; do
    kill -0 "$server"
    if grep -qx READY "$work/server.log"; then break; fi
    sleep .05
done
grep -qx READY "$work/server.log"
for trial in {1..8}; do
    for mode in async-ok sync-ok async-error sync-error; do
        kill -0 "$broker" "$server"
        timeout 8s "$work/reentry" "$sock" "$mode"
    done
done
test "$(grep -c '^SERVER RELEASE DATA STATUS OK$' "$work/server.log")" -eq 16
test "$(grep -c '^SERVER RELEASE STATUS ERROR$' "$work/server.log")" -eq 16
kill -0 "$broker" "$server"
echo 'PASS 32 private-broker trials with ordered deferred replies, success/error, sync/async controls and drained request lists'
echo 'NOTICE callback frame-address displacement only, not maximum stack consumption or daemon/ARM stack bound'
INNER
test "$(grep -c '^PASS REENTRY ' "$out/reentry.txt")" -eq 32
