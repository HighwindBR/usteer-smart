#!/usr/bin/env bash
# Short longitudinal capture, isolated frozen r24 daemon, synthetic APs.
set -Eeuo pipefail
repo="$(git rev-parse --show-toplevel)"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
out="$repo/pragmatic-p1-evidence"
mkdir "$out"
r24=35c9543293e2bd028c979664d9f889d96fbff8b8
test "$(git -C "$repo" rev-parse HEAD)" = "${GITHUB_SHA:?}"
test "$(git -C "$repo" rev-parse "$r24^{tree}")" = 58de7a95cef47fbdf462126e2bf5476fa66c1ee8
git -C "$repo" merge-base --is-ancestor "$r24" HEAD
git -C "$repo" diff --exit-code 92388b9c0abb4e66e2d27ae09b7c6a8c018bcdec HEAD -- observer CMakeLists.txt '*.c' '*.h'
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
mkdir "$work/r24-source"
git -C "$repo" archive "$r24" | tar -x -C "$work/r24-source"
cmake -S "$work/r24-source" -B "$work/r24-build" -DPKG_CONFIG=/bin/false -DCMAKE_PREFIX_PATH="$prefix" -DCMAKE_C_FLAGS="-I$prefix/include" -DCMAKE_EXE_LINKER_FLAGS="-L$prefix/lib -Wl,-rpath,$prefix/lib"
cmake --build "$work/r24-build" --target usteerd -j2
# Reuse the reviewed AP fixture, changing ONLY the synthetic census schedule
# in a scratch copy. No modifications to the original fixture or daemon.
git -C "$repo" show 92388b9c0abb4e66e2d27ae09b7c6a8c018bcdec:tests/observer_trace_pair_ap.c > "$work/pair.c"
python3 - "$work/pair.c" <<'PY'
import pathlib,sys
p=pathlib.Path(sys.argv[1])
s=p.read_text()
old="unsigned phase=churn_epoch%6, side=p==&peers[1];"
new="static const unsigned phases[]={0,1,0,2,3,4,5}; assert(churn_epoch<ARRAY_SIZE(phases)); unsigned phase=phases[churn_epoch], side=p==&peers[1];"
assert s.count(old)==1
p.write_text(s.replace(old,new))
PY
cc -std=gnu99 -Wall -Werror -I"$prefix/include" "$work/pair.c" -L"$prefix/lib" -Wl,-rpath,"$prefix/lib" -lubus -lubox -lblobmsg_json -o "$work/pair"
cc -std=gnu99 -Wall -Werror -fPIC -shared -I"$prefix/include" "$repo/tests/observer_trace_shim.c" -ldl -o "$work/shim.so"
{ git rev-parse HEAD HEAD^{tree} "$r24"; cc --version; node --version; sha256sum "$work/pair.c" "$work/r24-build/usteerd"; } > "$out/environment.txt"
sudo env LD_LIBRARY_PATH="$prefix/lib" OBSERVER_HOST_NETNS="$(readlink /proc/self/ns/net)" unshare --net -- sh -c 'ip link set lo up; exec python3 "$@"' sh "$repo/lab/pragmatic-rf/native-capture.py" "$work" | tee "$out/capture.json"
test ! -e "$work/p1"
node "$repo/lab/pragmatic-rf/native-capture.test.mjs" "$out/capture.json" | tee "$out/results.txt"
