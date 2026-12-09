#!/usr/bin/env bash
set -Eeuo pipefail
repo="$(git rev-parse --show-toplevel)"
out="$repo/w6x-integration-output"
mkdir -p "$out"
exec > >(tee "$out/lab-build.log") 2>&1
work="$(mktemp -d /tmp/usteer-lab.XXXXXX)"
trap 'rm -rf "$work"' EXIT
trap 'printf "ERROR: line %s: %s\n" "$LINENO" "$BASH_COMMAND" >&2' ERR
prefix="$work/prefix"
socket="$work/sock/ubus.sock"
mkdir -p "$prefix" "$work/sock" "$work/acl" "$work/baseline" "$work/candidate"
baseline=081a655bbcb97964481c593eb461ece6e7823e1e
candidate="$(git -C "$repo" rev-parse HEAD)"
ubox=7dd127841e82eb1cfb61185da37dde7b9bd9ba6d
ubus=24864e7840b3a02a9ef76284a373f6b2f00b8a9b
printf 'baseline=%s\ncandidate=%s\nlibubox=%s\nubus=%s\n' "$baseline" "$candidate" "$ubox" "$ubus" > "$out/source-pins.txt"
cc --version > "$out/native-compiler.txt"
uname -a >> "$out/native-compiler.txt"
fetch_pin() {
    local name="$1" pin="$2"
    git init -q "$work/$name"
    git -C "$work/$name" fetch --no-tags --depth=1 "https://github.com/openwrt/$name.git" "$pin"
    git -C "$work/$name" checkout --detach FETCH_HEAD
    test "$(git -C "$work/$name" rev-parse HEAD)" = "$pin"
}
fetch_pin libubox "$ubox"
fetch_pin ubus "$ubus"
# Only test dependency modification: bind the default RPC socket to this disposable lab.
# Neither tested usteerd source tree is modified.
grep -Fx 'SET(UBUS_UNIX_SOCKET "/var/run/ubus/ubus.sock")' "$work/ubus/CMakeLists.txt"
sed -i "s@SET(UBUS_UNIX_SOCKET \"/var/run/ubus/ubus.sock\")@SET(UBUS_UNIX_SOCKET \"$socket\")@" "$work/ubus/CMakeLists.txt"
git -C "$work/ubus" diff > "$out/private-socket.patch"
cmake -S "$work/libubox" -B "$work/libubox-build" \
    -DCMAKE_INSTALL_PREFIX="$prefix" -DBUILD_LUA=OFF -DBUILD_EXAMPLES=OFF -DABIVERSION=20260213
cmake --build "$work/libubox-build" -j2
cmake --install "$work/libubox-build"
export LD_LIBRARY_PATH="$prefix/lib"
cmake -S "$work/ubus" -B "$work/ubus-build" \
    -DCMAKE_PREFIX_PATH="$prefix" -DCMAKE_INSTALL_PREFIX="$prefix" \
    -DCMAKE_INSTALL_RPATH="$prefix/lib" -DBUILD_LUA=OFF -DBUILD_EXAMPLES=OFF -DABIVERSION=20251202
cmake --build "$work/ubus-build" -j2
cmake --install "$work/ubus-build"
git -C "$repo" archive "$baseline" | tar -xf - -C "$work/baseline"
git -C "$repo" archive "$candidate" | tar -xf - -C "$work/candidate"
for version in baseline candidate; do
    # No radio/netlink backend: these tests exercise config RPC, not wireless policy.
    cmake -S "$work/$version" -B "$work/$version-build" \
        -DPKG_CONFIG=/bin/false -DCMAKE_PREFIX_PATH="$prefix" \
        -DCMAKE_C_FLAGS="-I$prefix/include -fsanitize=undefined -fno-sanitize-recover=all" \
        -DCMAKE_EXE_LINKER_FLAGS="-L$prefix/lib -Wl,-rpath,$prefix/lib -fsanitize=undefined"
    cmake --build "$work/$version-build" --target usteerd -j2
    ldd "$work/$version-build/usteerd" > "$out/$version-ldd.txt"
done
cc -std=gnu99 -Wall -Wextra -Werror -I"$prefix/include" \
    "$repo/tests/ubus_duplicate.c" -L"$prefix/lib" -Wl,-rpath,"$prefix/lib" \
    -lubus -lubox -o "$work/duplicate"
cc -std=gnu99 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=all \
    "$repo/tests/steering_safety.c" -o "$work/steering-safety"
"$work/steering-safety" | tee "$out/steering-safety.log"
# Link the actual policy and RPC construction functions. Dead-code elimination
# excludes unrelated daemon handlers; the fixture intercepts only hostapd RPC.
cc -std=gnu99 -Os -Wall -ffunction-sections -fdata-sections \
    -fsanitize=undefined -fno-sanitize-recover=all -I"$prefix/include" \
    "$repo/tests/steering_policy.c" "$repo/band_steering.c" "$repo/policy.c" "$repo/ubus.c" "$repo/diagnostics.c" \
    -L"$prefix/lib" -Wl,-rpath,"$prefix/lib" -Wl,--gc-sections \
    -lubus -lubox -lblobmsg_json -o "$work/steering-policy"
"$work/steering-policy" | tee "$out/steering-policy.log"
python3 "$repo/tests/check_diagnostics.py" "$out/steering-policy.log" | tee "$out/diagnostics-test.log"
cc -std=gnu99 -O1 -g -Wall -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -fno-pie -no-pie \
    -I"$prefix/include" "$repo/tests/telemetry.c" "$repo/measurement.c" "$repo/timeout.c" "$repo/correlation.c" "$repo/quality.c" \
    -L"$prefix/lib" -Wl,-rpath,"$prefix/lib" -Wl,--wrap=realloc -lubox -lblobmsg_json -o "$work/telemetry"
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 "$work/telemetry" | tee "$out/telemetry.log"
python3 "$repo/tests/check_telemetry.py" "$out/telemetry.log" | tee "$out/telemetry-test.log"
cc -std=c99 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=all \
    "$repo/tests/quality.c" "$repo/quality.c" -o "$work/quality"
"$work/quality" | tee "$out/quality-test.log"
cc -std=c99 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=all \
    "$repo/tests/correlation.c" "$repo/correlation.c" -o "$work/correlation"
"$work/correlation" | tee "$out/correlation-test.log"
cc -std=gnu99 -Os -Wall -ffunction-sections -fdata-sections \
    -fsanitize=undefined -fno-sanitize-recover=all -I"$prefix/include" \
    "$repo/tests/request_rpc.c" "$repo/ubus.c" "$repo/correlation.c" \
    -L"$prefix/lib" -Wl,-rpath,"$prefix/lib" -Wl,--gc-sections \
    -lubus -lubox -lblobmsg_json -o "$work/request-rpc"
"$work/request-rpc" | tee "$out/request-rpc-test.log"

# ASan retains global tables and callback references. Link all native daemon
# sources rather than rely on dead-code elimination of unresolved references.
# The real main is renamed and never called; fixture does not connect to ubus.
core_flags=(-std=gnu99 -O1 -g -Wall -ffunction-sections -fdata-sections
    -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -fno-pie
    -I"$prefix/include")
cc "${core_flags[@]}" -Dmain=usteer_unused_daemon_main -c "$repo/main.c" -o "$work/core-main.o"
core_sources=("$repo/node.c" "$repo/sta.c" "$repo/policy.c" "$repo/ubus.c" "$repo/remote.c" "$repo/parse.c" "$repo/netifd.c" "$repo/timeout.c" "$repo/event.c" "$repo/measurement.c" "$repo/band_steering.c" "$repo/diagnostics.c" "$repo/correlation.c" "$repo/quality.c")
cc "${core_flags[@]}" -no-pie "$repo/tests/core_hardening.c" "$work/core-main.o" "${core_sources[@]}" \
    -L"$prefix/lib" -Wl,-rpath,"$prefix/lib" -Wl,--gc-sections -Wl,--wrap=calloc -Wl,--wrap=realloc \
    -Wl,--wrap=usteer_check_request -Wl,--wrap=usteer_send_sta_update \
    -Wl,--wrap=usteer_ubus_beacon_request -Wl,--wrap=usteer_ubus_bss_transition_request \
    -Wl,--wrap=usteer_ubus_kick_client -Wl,--wrap=usteer_ubus_trigger_link_measurement \
    -Wl,--wrap=usteer_ubus_band_steering_request \
    -lubus -lubox -lblobmsg_json -ljson-c -o "$work/core-hardening"
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
    "$work/core-hardening" | tee "$out/core-hardening-test.log"

# Exercise actual remote.c static update helpers through a dedicated fixture.
# Keep remote.c out of the linked sources: the fixture includes it once.
remote_sources=()
for src in "${core_sources[@]}"; do
    [[ "$src" == "$repo/remote.c" ]] || remote_sources+=("$src")
done
cc "${core_flags[@]}" -no-pie "$repo/tests/remote_oom.c" "$work/core-main.o" \
    "$repo/local_node.c" "${remote_sources[@]}" \
    -L"$prefix/lib" -Wl,-rpath,"$prefix/lib" -Wl,--gc-sections \
    -Wl,--wrap=calloc -Wl,--wrap=realloc -Wl,--wrap=strdup -Wl,--wrap=usock -Wl,--wrap=blob_memdup \
    -lubus -lubox -lblobmsg_json -ljson-c -o "$work/remote-oom"
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 \
    "$work/remote-oom" | tee "$out/remote-oom-test.log"

# Same instrumented native daemon sources, with netifd included by the fixture.
reentrant_sources=()
for src in "${core_sources[@]}"; do
    [[ "$src" == "$repo/netifd.c" ]] || reentrant_sources+=("$src")
done
cc "${core_flags[@]}" -no-pie "$repo/tests/ubus_reentrancy.c" "$work/core-main.o" \
    "$repo/local_node.c" "${reentrant_sources[@]}" \
    -L"$prefix/lib" -Wl,-rpath,"$prefix/lib" -Wl,--gc-sections \
    -lubus -lubox -lblobmsg_json -ljson-c -o "$work/ubus-reentrancy"
sudo env LD_LIBRARY_PATH="$prefix/lib" python3 "$repo/tests/reentrancy_lab.py" "$work" "$out"

# ubusd ACL authorization expects uid 0 for unrestricted configuration calls.
# Private socket, empty ACL directory, no hostapd, no connection to a live OpenWrt.
sudo env LD_LIBRARY_PATH="$prefix/lib" UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
    python3 "$repo/tests/ubus_regression.py" "$work" "$out"
