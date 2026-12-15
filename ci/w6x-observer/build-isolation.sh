#!/usr/bin/env bash
# Native isolated laboratory; no physical device, RF or production APK.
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
for sym in obs_normalize obs_history_begin obs_decide obs_snapshot_init obs_registry_init obs_runtime_owner_start obs_lease_coord_tick; do
    grep -Eq "[[:space:]]$sym$" "$work/lab-symbols"
done
cmp "$work/default-usteerd" "$build/usteerd"
if grep -Eq '[[:space:]](obs_(fixture|test|startup|wire)_[[:alnum:]_]+|obs_(lease_gate|lease_coord)_commit_synthetic_uninterrupted)$' "$work/lab-symbols"; then exit 1; fi
if grep -Fq usteerd-observer-lab "$build/cmake_install.cmake"; then exit 1; fi
echo 'PASS distinct lab links Observer core and has no install rule'
sha256sum "$build/usteerd" "$build/usteerd-observer-lab"
echo 'PASS build isolation only; no daemon execution or operational zero-action claim'


# Separate actual frozen-source build and first bounded differential trace.
# Extract only into disposable work; no checkout/ref or production changes.
mkdir "$work/r24-source"
git -C "$repo" archive 35c9543293e2bd028c979664d9f889d96fbff8b8 | tar -x -C "$work/r24-source"
cmake -S "$work/r24-source" -B "$work/r24-build" -DPKG_CONFIG=/bin/false -DCMAKE_PREFIX_PATH="$prefix" \
    -DCMAKE_C_FLAGS="-I$prefix/include -fsanitize=undefined -fno-sanitize-recover=all" \
    -DCMAKE_EXE_LINKER_FLAGS="-L$prefix/lib -Wl,-rpath,$prefix/lib -fsanitize=undefined"
cmake --build "$work/r24-build" --target usteerd -j2
cc -std=gnu99 -Wall -Werror -I"$prefix/include" "$repo/tests/observer_trace_ap.c" \
    -L"$prefix/lib" -Wl,-rpath,"$prefix/lib" -lubus -lubox -lblobmsg_json -o "$work/observer-trace-ap"
cc -std=gnu99 -Wall -Werror -fPIC -shared -I"$prefix/include" "$repo/tests/observer_trace_shim.c" \
    -ldl -o "$work/observer-trace-shim.so"
cc -std=gnu99 -Wall -Werror "$repo/tests/observer_trace_network_control.c" -o "$work/observer-trace-network-control"
# Reuse the already reviewed independent computational fixture, compiled
# without libubus or the live daemon. UBSan here; ASan in offline CI.
(
    cd "$repo"
    cc -std=c99 -Wall -Wextra -Werror -Wconversion -Wshadow -pedantic -O1 -g \
        -fsanitize=undefined -fno-sanitize-recover=all \
        observer/normalize.c observer/discovery.c observer/completed.c observer/continuity.c observer/assembly.c \
        observer/registry.c observer/lease_gate.c observer/history.c observer/candidates.c observer/decision.c \
        observer/snapshot.c observer/coordinator.c observer/lease_coordinator.c tests/observer_lease_coordinator.c \
        -o "$work/observer-trace-compute"
)
nm -u "$work/observer-trace-compute" > "$work/trace-compute-imports"
if grep -Eq '[[:space:]](ubus_[[:alnum:]_]+|socket|sendmsg|sendto|send|system|execve)(@|$)' "$work/trace-compute-imports"; then exit 1; fi
sudo env LD_LIBRARY_PATH="$prefix/lib" python3 "$repo/ci/w6x-observer/action-trace.py" "$work"
cc -std=gnu99 -Wall -Werror -I"$prefix/include" "$repo/tests/observer_trace_pair_ap.c" \
    -L"$prefix/lib" -Wl,-rpath,"$prefix/lib" -lubus -lubox -lblobmsg_json -o "$work/observer-trace-pair-ap"
sudo env LD_LIBRARY_PATH="$prefix/lib" python3 "$repo/ci/w6x-observer/action-trace-pair.py" "$work"
# Relink the same compiled objects with a read-only BTM identity wrapper.
# The ordinary executables remain untouched, no added RPC or synthetic authority.
reentry_fixture() {
    local source="$1" objects="$2" output="$3"
    shift 3
    local -a inputs
    mapfile -d '' inputs < <(find "$objects" -name '*.o' -type f -print0 | sort -z)
    test "${#inputs[@]}" -gt 10
    cc -std=gnu99 -Wall -Werror -O1 -g -fsanitize=undefined -fno-sanitize-recover=all \
        -I"$source" -I"$prefix/include" "$@" -c "$repo/tests/observer_trace_reentry_identity.c" -o "$output.o"
    cc -fsanitize=undefined -fno-sanitize-recover=all "${inputs[@]}" "$output.o" \
        -Wl,--wrap=usteer_ubus_bss_transition_request \
        -L"$prefix/lib" -Wl,-rpath,"$prefix/lib" -lubus -lubox -lblobmsg_json -ljson-c -o "$output"
}
reentry_fixture "$work/r24-source" "$work/r24-build/CMakeFiles/usteerd.dir" "$work/reentry-r24"
reentry_fixture "$repo" "$build/CMakeFiles/usteerd.dir" "$work/reentry-default"
reentry_fixture "$repo" "$build/CMakeFiles/usteerd-observer-lab.dir" "$work/reentry-lab" \
    -DUSTEER_OBSERVER_LAB=1 -DUSTEER_OBSERVER_RUNTIME_ONLY=1
for normal in "$work/r24-build/usteerd" "$build/usteerd" "$build/usteerd-observer-lab"; do
    if nm --defined-only "$normal" | grep -Fq '__wrap_usteer_ubus_bss_transition_request'; then exit 1; fi
done
sudo env LD_LIBRARY_PATH="$prefix/lib" OBSERVER_HOST_NETNS="$(readlink /proc/self/ns/net)" \
    unshare --net -- python3 "$repo/ci/w6x-observer/action-trace-reentry.py" "$work"
# Recurring context-stable reentry: separate AP fixture, not the soak server.
cc -std=gnu99 -Wall -Werror -I"$prefix/include" "$repo/tests/observer_trace_settled_ap.c" \
    -L"$prefix/lib" -Wl,-rpath,"$prefix/lib" -lubus -lubox -lblobmsg_json -o "$work/observer-trace-settled-ap"
# Same relink recipe, a different read-only identity wrapper.
settled_fixture() {
    local source="$1" objects="$2" output="$3"
    shift 3
    local -a inputs
    mapfile -d '' inputs < <(find "$objects" -name '*.o' -type f -print0 | sort -z)
    test "${#inputs[@]}" -gt 10
    cc -std=gnu99 -Wall -Werror -O1 -g -fsanitize=undefined -fno-sanitize-recover=all \
        -I"$source" -I"$prefix/include" "$@" -c "$repo/tests/observer_trace_settled_identity.c" -o "$output.o"
    cc -fsanitize=undefined -fno-sanitize-recover=all "${inputs[@]}" "$output.o" \
        -Wl,--wrap=usteer_ubus_bss_transition_request \
        -L"$prefix/lib" -Wl,-rpath,"$prefix/lib" -lubus -lubox -lblobmsg_json -ljson-c -o "$output"
}
settled_fixture "$work/r24-source" "$work/r24-build/CMakeFiles/usteerd.dir" "$work/settled-r24"
settled_fixture "$repo" "$build/CMakeFiles/usteerd.dir" "$work/settled-default"
settled_fixture "$repo" "$build/CMakeFiles/usteerd-observer-lab.dir" "$work/settled-lab" \
    -DUSTEER_OBSERVER_LAB=1 -DUSTEER_OBSERVER_RUNTIME_ONLY=1
sudo env LD_LIBRARY_PATH="$prefix/lib" OBSERVER_HOST_NETNS="$(readlink /proc/self/ns/net)" \
    unshare --net -- python3 "$repo/ci/w6x-observer/action-trace-settled.py" "$work"
# A separate kernel network namespace with loopback and an internal veth pair is mandatory.
# The Python supervisor checks the namespace and interfaces before sending.
# No fallback to runner networking; retain the IP-send interposer as well.
cc -std=gnu99 -Wall -Werror -I"$prefix/include" "$repo/tests/observer_trace_remote_packet.c" \
    -L"$prefix/lib" -Wl,-rpath,"$prefix/lib" -lubox -o "$work/observer-trace-remote-packet"
sudo env LD_LIBRARY_PATH="$prefix/lib" OBSERVER_HOST_NETNS="$(readlink /proc/self/ns/net)" \
    unshare --net -- python3 "$repo/ci/w6x-observer/action-trace-remote.py" "$work"
# Relink exact already-compiled daemon objects with a test-only node handler.
# No CMake target/install rule, no nl80211/RF, no synthetic code in normal binaries.
beacon_fixture() {
    local source="$1" objects="$2" output="$3"
    shift 3
    local -a inputs
    mapfile -d '' inputs < <(find "$objects" -name '*.o' -type f -print0 | sort -z)
    test "${#inputs[@]}" -gt 10
    cc -std=gnu99 -Wall -Werror -O1 -g -fsanitize=undefined -fno-sanitize-recover=all \
        -I"$source" -I"$prefix/include" "$@" -c "$repo/tests/observer_trace_beacon_identity.c" -o "$output.o"
    cc -fsanitize=undefined -fno-sanitize-recover=all "${inputs[@]}" "$output.o" \
        -L"$prefix/lib" -Wl,-rpath,"$prefix/lib" -lubus -lubox -lblobmsg_json -ljson-c -o "$output"
}
beacon_fixture "$work/r24-source" "$work/r24-build/CMakeFiles/usteerd.dir" "$work/beacon-r24"
beacon_fixture "$repo" "$build/CMakeFiles/usteerd.dir" "$work/beacon-default"
beacon_fixture "$repo" "$build/CMakeFiles/usteerd-observer-lab.dir" "$work/beacon-lab" \
    -DUSTEER_OBSERVER_LAB=1 -DUSTEER_OBSERVER_RUNTIME_ONLY=1
for normal in "$work/r24-build/usteerd" "$build/usteerd" "$build/usteerd-observer-lab"; do
    if nm --defined-only "$normal" | grep -Fq 'beacon_fixture_init'; then exit 1; fi
done
sudo env LD_LIBRARY_PATH="$prefix/lib" python3 "$repo/ci/w6x-observer/action-trace-beacon.py" "$work"


# Real private callback fixture; main is linked under another name, never run.
flags=(-std=gnu99 -O1 -g -Wall -Werror -fno-pie -fno-omit-frame-pointer
    -fsanitize=address,undefined -fno-sanitize-recover=all -I"$prefix/include"
    -DUSTEER_OBSERVER_LAB=1)
cc "${flags[@]}" -Dmain=usteer_unused_daemon_main -c "$repo/main.c" -o "$work/coverage-main.o"
sources=(node.c sta.c policy.c ubus.c remote.c parse.c netifd.c timeout.c event.c measurement.c band_steering.c diagnostics.c correlation.c quality.c observer/coverage.c observer/lifetime.c observer/daemon_lifetime.c observer/session.c observer/request.c observer/discovery.c observer/completed.c observer/scope.c observer/r24_input.c observer/normalize.c observer/runtime_owner.c observer/continuity.c observer/history.c observer/coordinator.c observer/assembly.c observer/lease_gate.c observer/lease_coordinator.c observer/registry.c observer/candidates.c observer/decision.c observer/snapshot.c)
for i in "${!sources[@]}"; do sources[$i]="$repo/${sources[$i]}"; done
cc "${flags[@]}" -no-pie "$repo/tests/observer_capture_callback.c" "$work/coverage-main.o" "${sources[@]}" \
    -L"$prefix/lib" -Wl,-rpath,"$prefix/lib" -Wl,--wrap=calloc -lubus -lubox -lblobmsg_json -ljson-c -o "$work/observer-capture-callback"
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 "$work/observer-capture-callback"

# Private broker for actual AP object allocation/free; no daemon main or RF.
cc "${flags[@]}" -no-pie "$repo/tests/observer_lifetime_callback.c" "$work/coverage-main.o" "${sources[@]}" \
    -L"$prefix/lib" -Wl,-rpath,"$prefix/lib" -Wl,--wrap=calloc -lubus -lubox -lblobmsg_json -ljson-c -o "$work/observer-lifetime-callback"
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 "$work/observer-lifetime-callback" --stop-before-start
cc "${flags[@]}" -no-pie "$repo/tests/observer_session.c" "$repo/observer/session.c" \
    -Wl,--wrap=getrandom -o "$work/observer-session"
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 "$work/observer-session"
# Real main with forced entropy failure; any attempted broker connect aborts.
cc "${flags[@]}" -no-pie "$repo/main.c" "$repo/local_node.c" "${sources[@]}" "$repo/tests/observer_session_fault.c" \
    -L"$prefix/lib" -Wl,-rpath,"$prefix/lib" -Wl,--wrap=getrandom -Wl,--wrap=ubus_connect \
    -lubus -lubox -lblobmsg_json -ljson-c -o "$work/observer-session-fault"
# Bounded request staging, original times, capacity and clock regressions.
cc "${flags[@]}" -no-pie "$repo/tests/observer_request.c" "$repo/observer/request.c" -o "$work/observer-request"
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 "$work/observer-request"
# Bounded discovery evidence, not configured scope or complete live topology.
cc "${flags[@]}" -no-pie "$repo/tests/observer_discovery.c" "$repo/observer/discovery.c" -o "$work/observer-discovery"
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 "$work/observer-discovery"
# Completed per-AP captures: original DATA time and consume-once boundary.
cc "${flags[@]}" -no-pie "$repo/tests/observer_completed.c" "$repo/observer/completed.c" -o "$work/observer-completed"
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 "$work/observer-completed"
# Pure bounded assembly, explicit synthetic scope; deliberately not wired into daemon.
cc "${flags[@]}" -no-pie "$repo/tests/observer_assembly.c" "$repo/observer/assembly.c" \
    "$repo/observer/discovery.c" "$repo/observer/completed.c" "$repo/observer/registry.c" \
    "$repo/observer/continuity.c" "$repo/observer/normalize.c" -o "$work/observer-assembly"
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 "$work/observer-assembly"
# Explicit authority + continuity lease, offline only, not Registry topology.
cc "${flags[@]}" -no-pie "$repo/tests/observer_continuity.c" "$repo/observer/continuity.c" \
    "$repo/observer/discovery.c" "$repo/observer/completed.c" "$repo/observer/normalize.c" \
    "$repo/observer/assembly.c" "$repo/observer/registry.c" -o "$work/observer-continuity"
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 "$work/observer-continuity"
# Explicit expected membership, not continuity authority.
cc "${flags[@]}" -no-pie "$repo/tests/observer_scope.c" "$repo/observer/scope.c" \
    "$repo/observer/discovery.c" -o "$work/observer-scope"
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 "$work/observer-scope"
# Real asynchronous get_clients fixture (same private broker).
cc "${flags[@]}" -DUSTEER_OBSERVER_BOUNDARY_FIXTURE=1 -no-pie "$repo/tests/observer_async_callback.c" "$repo/tests/observer_lease_boundary.c" "$repo/observer/startup_scope.c" "$work/coverage-main.o" "${sources[@]}" \
    -L"$prefix/lib" -Wl,-rpath,"$prefix/lib" -lubus -lubox -lblobmsg_json -ljson-c -o "$work/observer-async-callback"
# Pure runtime owner lifecycle, including denied/stale/terminal paths.
cc "${flags[@]}" -DUSTEER_OBSERVER_RUNTIME_ONLY=1 -no-pie "$repo/tests/observer_runtime_owner.c" \
    "$repo/observer/runtime_owner.c" "$repo/observer/lease_coordinator.c" "$repo/observer/lease_gate.c" \
    "$repo/observer/coordinator.c" "$repo/observer/continuity.c" "$repo/observer/assembly.c" \
    "$repo/observer/discovery.c" "$repo/observer/completed.c" "$repo/observer/registry.c" \
    "$repo/observer/history.c" "$repo/observer/candidates.c" "$repo/observer/decision.c" \
    "$repo/observer/snapshot.c" "$repo/observer/normalize.c" -o "$work/observer-runtime-owner"
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 "$work/observer-runtime-owner"
# Raw blobmsg wire adapter with pinned libubox, never in daemon binaries.
cc "${flags[@]}" -no-pie "$repo/tests/observer_wire.c" "$repo/observer/wire.c" \
    "$repo/observer/snapshot.c" "$repo/observer/normalize.c" \
    -L"$prefix/lib" -Wl,-rpath,"$prefix/lib" -lblobmsg_json -lubox -ljson-c -o "$work/observer-wire"
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 "$work/observer-wire"
# Real broker ACL with distinct non-root identities, private directory only.
cc "${flags[@]}" -no-pie "$repo/tests/observer_wire_acl.c" "$repo/observer/wire.c" \
    "$repo/observer/snapshot.c" "$repo/observer/normalize.c" \
    -L"$prefix/lib" -Wl,-rpath,"$prefix/lib" -lubus -lblobmsg_json -lubox -ljson-c -o "$work/observer-wire-acl"
sudo env LD_LIBRARY_PATH="$prefix/lib" python3 "$repo/ci/w6x-observer/wire-acl.py" "$work"
# Reuse the established private-broker pattern: root only in ephemeral CI.
# A single supervisor owns both child processes and reports startup errors.
sudo env LD_LIBRARY_PATH="$prefix/lib" python3 "$repo/ci/w6x-observer/lifetime-broker.py" "$work"
