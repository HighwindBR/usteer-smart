#!/bin/sh
# Diagnostic stages for an offline, disposable OpenWrt ARM64 QEMU guest.
set -u
INIT=/etc/init.d/usteer
BIN=/sbin/usteerd
SO=/mnt/lab/a6_guest_inject.so
WRAPPER=/mnt/lab/usteerd-wrapper.sh
BACKUP=/tmp/a6-usteer-init.before-wrapper
PASSIVE='{"local_mode":true,"aggressiveness":0,"interfaces":[],"ssid_list":[],"aggressiveness_mac_list":[],"suppress_btm_query_replies":true,"assoc_steering":false,"probe_steering":false,"load_kick_enabled":false,"target_measurement_enabled":false}'
NEW='{"ssid_list":["a6-test-ssid"],"aggressiveness":2}'
direct_pid=

dump() {
    echo "=== A6_DIAGNOSTICS ==="
    awk '{print "UPTIME_SECONDS=" $1}' /proc/uptime
    ls -l "$INIT" "$BIN" "$WRAPPER" "$SO" 2>&1 || :
    mount | grep '/mnt/lab' || :
    pidof usteerd || :
    ubus -t 3 call service list '{"name":"usteer","verbose":true}' || :
    ubus -t 3 call usteer get_config || :
    for item in /tmp/a6-loader-trace /tmp/a6-trace /tmp/a6-wrapper.log \
                /tmp/a6-daemon.stderr /tmp/a6-direct.stderr /tmp/a6-preload.stderr; do
        echo "=== $item ==="
        tail -40 "$item" 2>/dev/null || :
    done
    logread 2>/dev/null | grep -i 'usteer\|procd' | tail -30 || :
    dmesg 2>/dev/null | tail -20 || :
}
fatal() {
    echo "RESULT $1 BLOCKED"
    dump
    exit 1
}
wait_stable() {
    n=0
    while [ "$n" -lt 90 ]; do
        uptime=$(awk '{print int($1)}' /proc/uptime)
        if [ "$uptime" -ge 40 ] &&
           pidof usteerd >/dev/null 2>&1 &&
           ubus -t 3 call usteer get_config >/tmp/a6-original-config 2>/dev/null; then
            echo "RESULT BASELINE_READY PASS uptime=$uptime"
            return 0
        fi
        n=$((n + 1))
        sleep 2
    done
    fatal BASELINE_READY
}
smoke() {
    [ -x "$WRAPPER" ] || fatal WRAPPER_EXEC
    [ -r "$SO" ] || fatal PRELOAD_READABLE
    [ -x "$BIN" ] || fatal DAEMON_EXEC
    rm -f /tmp/a6-loader-trace /tmp/a6-preload.stderr
    LD_PRELOAD="$SO" /bin/true >/tmp/a6-preload.stdout 2>/tmp/a6-preload.stderr || fatal PRELOAD_SMOKE
    grep -q 'A6_LOADED' /tmp/a6-loader-trace || fatal PRELOAD_NOT_LOADED
    echo "RESULT PRELOAD_SMOKE PASS"
}
cleanup_direct() {
    if [ -n "$direct_pid" ]; then
        kill "$direct_pid" 2>/dev/null || :
        wait "$direct_pid" 2>/dev/null || :
    fi
    "$INIT" start >/dev/null 2>&1 || :
}
direct() {
    wait_stable
    smoke
    "$INIT" stop || fatal STOP_BEFORE_DIRECT
    n=0
    while ubus -t 1 call usteer get_config >/dev/null 2>&1; do
        n=$((n + 1)); [ "$n" -lt 10 ] || fatal STALE_UBUS_OBJECT; sleep 1
    done
    rm -f /tmp/a6-direct.stderr /tmp/a6-loader-trace /tmp/a6-arm /tmp/a6-trace
    LD_PRELOAD="$SO" "$BIN" -c "$PASSIVE" >/tmp/a6-direct.stdout 2>/tmp/a6-direct.stderr &
    direct_pid=$!
    trap cleanup_direct 0
    n=0
    until ubus -t 2 call usteer get_config >/tmp/a6-direct-config 2>/dev/null; do
        kill -0 "$direct_pid" 2>/dev/null || fatal DIRECT_DAEMON_EXIT
        n=$((n + 1)); [ "$n" -lt 15 ] || fatal DIRECT_DAEMON_TIMEOUT; sleep 1
    done
    grep -Fq 'a6_guest_inject.so' "/proc/$direct_pid/maps" || fatal DIRECT_MAPS
    grep -q "A6_LOADED pid=$direct_pid" /tmp/a6-loader-trace || fatal DIRECT_LOADER
    echo "RESULT DIRECT_PRELOADED_START PASS pid=$direct_pid"
    cleanup_direct
    direct_pid=
    trap - 0
}
procd() {
    wait_stable
    smoke
    [ -f "$BACKUP" ] || cp -p "$INIT" "$BACKUP" || fatal INIT_BACKUP
    if ! grep -q '^PROG=/mnt/lab/usteerd-wrapper.sh$' "$INIT"; then
        sed -i 's@^PROG=/sbin/usteerd$@PROG=/mnt/lab/usteerd-wrapper.sh@' "$INIT" || fatal INIT_GUEST_PATCH
    fi
    grep -q '^PROG=/mnt/lab/usteerd-wrapper.sh$' "$INIT" || fatal INIT_GUEST_PATCH
    rm -f /tmp/a6-wrapper.log /tmp/a6-daemon.stderr /tmp/a6-loader-trace
    "$INIT" restart >/tmp/a6-restart.stdout 2>/tmp/a6-restart.stderr
    rc=$?
    echo "OBS PROCD_RESTART_RC=$rc"
    [ "$rc" -eq 0 ] || fatal PROCD_RESTART
    n=0
    until ubus -t 2 call usteer get_config >/tmp/a6-procd-config 2>/dev/null; do
        n=$((n + 1)); [ "$n" -lt 15 ] || fatal PROCD_UBUS; sleep 1
    done
    pid=$(pidof usteerd) || fatal PROCD_PID
    grep -Fq 'a6_guest_inject.so' "/proc/$pid/maps" || fatal PROCD_MAPS
    grep -q "A6_LOADED pid=$pid" /tmp/a6-loader-trace || fatal PROCD_LOADER
    echo "RESULT PROCD_PRELOADED_START PASS pid=$pid"
}
rpc() {
    [ -f "$BACKUP" ] || fatal NO_PROCD_TEST
    pid=$(pidof usteerd) || fatal NO_PROCD_DAEMON
    grep -Fq 'a6_guest_inject.so' "/proc/$pid/maps" || fatal NO_PROCD_PRELOAD
    full='{"local_mode":true,"aggressiveness":2,"interfaces":["lab-next0","lab-next1"],"ssid_list":["a6-test-ssid"],"aggressiveness_mac_list":["02:00:00:00:00:01,2"],"node_up_script":"/bin/true"}'
    partial='{"aggressiveness":2,"interfaces":["lab-next0","lab-next1"],"ssid_list":["a6-test-ssid"],"aggressiveness_mac_list":["02:00:00:00:00:01,2"],"node_up_script":"/bin/true"}'
    for spec in 'set_config 1' 'set_config 2' 'update_config 1' 'update_config 2'; do
        set -- $spec
        method=$1
        ordinal=$2
        case "$method" in
            set_config) payload=$full ;;
            update_config) payload=$partial ;;
        esac
        ubus -t 3 call usteer set_config "$PASSIVE" >/dev/null || fatal BASELINE_SET_CONFIG
        ubus -t 3 call usteer get_config >/tmp/a6-before || fatal BEFORE_CONFIG
        pid=$(pidof usteerd) || fatal BEFORE_PID
        rm -f /tmp/a6-arm /tmp/a6-trace
        printf 'blob_memdup %s rpc-%s-%s-%s\n' "$ordinal" "$method" "$ordinal" "$$" >/tmp/a6-arm
        ubus -t 3 call usteer "$method" "$payload" >/tmp/a6-rpc.out 2>/tmp/a6-rpc.err
        rc=$?
        ubus -t 3 call usteer get_config >/tmp/a6-after || fatal AFTER_CONFIG
        echo "OBS RPC method=$method ordinal=$ordinal rc=$rc pid=$pid"
        cat /tmp/a6-rpc.out /tmp/a6-rpc.err /tmp/a6-trace
        sha256sum /tmp/a6-before /tmp/a6-after
        [ "$rc" -ne 0 ] || fatal RPC_ACCEPTED_AFTER_OOM
        grep -q "^blob_memdup $ordinal FAIL pid=$pid$" /tmp/a6-trace || fatal RPC_FAULT_NOT_REACHED
        grep -q "^A6_CALLER module=.*/usteerd pid=$pid$" /tmp/a6-trace || fatal RPC_WRONG_MODULE
        cmp -s /tmp/a6-before /tmp/a6-after || fatal RPC_CHANGED_PROFILE
        [ "$(pidof usteerd)" = "$pid" ] || fatal RPC_CHANGED_PID
        [ ! -e /tmp/a6-arm ] || fatal RPC_FAULT_NOT_CONSUMED
        ubus -t 3 call usteer "$method" "$payload" >/dev/null || fatal RPC_RECOVERY
        ubus -t 3 call usteer get_config | grep -q a6-test-ssid || fatal RPC_RECOVERY_STATE
        echo "RESULT LIVE_$method""_BLOB_MEMDUP_$ordinal""_PASS pid=$pid"
    done
}
startup_oom() {
    [ -f "$BACKUP" ] || fatal NO_PROCD_TEST
    uci set 'usteer.@usteer[0].local_mode=1' || fatal UCI_MODE
    uci -q delete 'usteer.@usteer[0].ssid_list' || :
    uci add_list 'usteer.@usteer[0].ssid_list=a6-boot-ssid' || fatal UCI_SSID
    uci commit usteer || fatal UCI_COMMIT
    "$INIT" restart >/tmp/a6-start-valid.out 2>/tmp/a6-start-valid.err || fatal START_VALID_CONTROL
    ubus -t 3 call usteer get_config >/tmp/a6-start-control || fatal START_VALID_CONFIG
    pid=$(pidof usteerd) || fatal START_VALID_PID
    grep -Fq 'a6_guest_inject.so' "/proc/$pid/maps" || fatal START_PRELOAD
    rm -f /tmp/a6-arm /tmp/a6-trace
    printf 'blob_memdup 1 startup-%s\n' "$$" >/tmp/a6-arm
    "$INIT" restart >/tmp/a6-start-oom.out 2>/tmp/a6-start-oom.err
    rc=$?
    echo "OBS MANAGED_OOM_RESTART_RC=$rc"
    cat /tmp/a6-start-oom.out /tmp/a6-start-oom.err /tmp/a6-trace
    [ "$rc" -ne 0 ] || fatal START_OOM_ACCEPTED
    grep -q '^blob_memdup 1 FAIL pid=' /tmp/a6-trace || fatal START_OOM_NOT_TRIGGERED
    grep -q '^A6_CALLER module=.*/usteerd pid=' /tmp/a6-trace || fatal START_OOM_WRONG_MODULE
    if pidof usteerd >/dev/null 2>&1; then fatal START_OOM_LEFT_DAEMON; fi
    if ubus -t 2 call usteer get_config >/dev/null 2>&1; then fatal START_OOM_LEFT_UBUS; fi
    echo 'RESULT MANAGED_START_OOM_FAIL_CLOSED PASS'
    rm -f /tmp/a6-arm
    "$INIT" start >/tmp/a6-start-recovered.out 2>/tmp/a6-start-recovered.err || fatal START_RECOVERY
    ubus -t 3 call usteer get_config | grep -q a6-boot-ssid || fatal START_RECOVERY_STATE
    echo 'RESULT MANAGED_START_OOM_RECOVERY PASS'
}
restore() {
    [ -f "$BACKUP" ] || fatal NO_INIT_BACKUP
    cp -p "$BACKUP" "$INIT" || fatal RESTORE_INIT
    "$INIT" restart || fatal RESTORE_SERVICE
    echo "RESULT ORIGINAL_INIT_RESTORED PASS"
}
[ "$#" -eq 1 ] || { echo "Usage: $0 baseline|smoke|direct|procd|rpc|startup_oom|restore"; exit 2; }
case "$1" in
    baseline) wait_stable ;;
    smoke) wait_stable; smoke ;;
    direct) direct ;;
    procd) procd ;;
    rpc) rpc ;;
    startup_oom) startup_oom ;;
    restore) restore ;;
    *) exit 2 ;;
esac
