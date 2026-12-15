#!/usr/bin/env bash
# Disposable native measurement, not target execution or deployment.
set -Eeuo pipefail
repo="$(git rev-parse --show-toplevel)"
mode="${1:-measure}"
case "$mode" in measure|churn|soak) ;; *) exit 2;; esac
out="$repo/observer-resource-evidence"
mkdir "$out"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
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
mkdir "$work/r24-source"
git -C "$repo" archive "$r24" | tar -x -C "$work/r24-source"
configure() {
    cmake -S "$1" -B "$2" -DPKG_CONFIG=/bin/false -DCMAKE_PREFIX_PATH="$prefix" \
        -DCMAKE_C_FLAGS="-I$prefix/include -fstack-usage" \
        -DCMAKE_EXE_LINKER_FLAGS="-L$prefix/lib -Wl,-rpath,$prefix/lib" "${@:3}"
}
configure "$work/r24-source" "$work/r24-build"
cmake --build "$work/r24-build" --target usteerd -j2
configure "$repo" "$work/build" -DUSTEER_OBSERVER_LAB=ON
cmake --build "$work/build" --target usteerd usteerd-observer-lab -j2
for target in r24-build/CMakeFiles/usteerd.dir build/CMakeFiles/usteerd.dir build/CMakeFiles/usteerd-observer-lab.dir; do
    label="$(echo "$target" | tr / _)"
    find "$work/$target" -name '*.su' -type f -print0 | sort -z | xargs -0 -r cat > "$out/$label-stack.txt"
    test -s "$out/$label-stack.txt"
    echo "STACK FRAMES $label (individual frames, not total call chain)"
    sort -t "$(printf '\t')" -k2,2nr "$out/$label-stack.txt" | sed -n '1,15p' > "$out/$label-stack-top.txt"
    cat "$out/$label-stack-top.txt"
done
cc -std=gnu99 -Wall -Werror -I"$prefix/include" "$repo/tests/observer_trace_pair_ap.c" \
    -L"$prefix/lib" -Wl,-rpath,"$prefix/lib" -lubus -lubox -lblobmsg_json -o "$work/observer-trace-pair-ap"
cc -std=gnu99 -Wall -Werror -fPIC -shared -I"$prefix/include" "$repo/tests/observer_trace_shim.c" \
    -ldl -o "$work/observer-trace-shim.so"
# Namespace only, no default route, no real RF. Use the same shim in every variant.
args=("$work")
if [[ "$mode" == soak ]]; then args+=(soak); fi
sudo env LD_LIBRARY_PATH="$prefix/lib" OBSERVER_HOST_NETNS="$(readlink /proc/self/ns/net)" \
    unshare --net -- sh -c 'ip link set lo up; exec python3 "$@"' sh \
    "$repo/ci/w6x-resources/${mode/soak/churn}.py" "${args[@]}" | tee "$out/measurements.txt"
