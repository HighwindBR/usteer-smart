#!/bin/sh
# Lab-only opt-in original-daemon OOM via libc allocator overrides.
# No production, real Wi-Fi, or physical W6x access.
set -u
INIT=/etc/init.d/usteer
PRELOAD=/mnt/lab/a6_guest_inject_libc.so
BACKUP=/tmp/a6-usteer-init.before-wrapper
PASSIVE='{"local_mode":true,"aggressiveness":0,"interfaces":[],"ssid_list":[],"aggressiveness_mac_list":[],"suppress_btm_query_replies":true,"assoc_steering":false,"probe_steering":false,"load_kick_enabled":false,"target_measurement_enabled":false}'
FULL='{"local_mode":true,"aggressiveness":2,"interfaces":["lab-next0","lab-next1"],"ssid_list":["a6-test-ssid"],"aggressiveness_mac_list":["02:00:00:00:00:01,2"],"node_up_script":"/bin/true"}'
PARTIAL='{"aggressiveness":2,"interfaces":["lab-next0","lab-next1"],"ssid_list":["a6-test-ssid"],"aggressiveness_mac_list":["02:00:00:00:00:01,2"],"node_up_script":"/bin/true"}'
die() {
    echo "RESULT LIBC_$1 BLOCKED"
    for p in /tmp/a6-libc-restart.err /tmp/a6-libc-err /tmp/a6-libc-direct.stderr \
             /tmp/a6-libc-smoke.stderr /tmp/a6-daemon.stderr /tmp/a6-wrapper.log \
             /tmp/a6-loader-trace /tmp/a6-trace; do
        echo "=== $p ==="
        tail -40 "$p" 2>/dev/null || :
    done
    pidof usteerd || :
    ubus -t 3 call service list '{"name":"usteer","verbose":true}' || :
    ubus -t 3 call usteer get_config || :
    logread 2>/dev/null | grep -i 'usteer\|procd' | tail -30 || :
    dmesg 2>/dev/null | tail -20 || :
    exit 1
}
[ "$#" -eq 1 ] || exit 2
case "$1" in
prepare)
    [ -f "$BACKUP" ] && [ -r "$PRELOAD" ] || die PRECONDITION
    rm -f /tmp/a6-arm /tmp/a6-libc-smoke.stderr /tmp/a6-libc-direct.stderr /tmp/a6-libc-direct.stdout
    LD_PRELOAD="$PRELOAD" /bin/true >/tmp/a6-libc-smoke.stdout 2>/tmp/a6-libc-smoke.stderr || die PRELOAD_SMOKE
    grep -q 'A6_LOADED pid=' /tmp/a6-loader-trace || die PRELOAD_MARKER
    echo "RESULT LIBC_PRELOAD_SMOKE PASS"
    "$INIT" stop || die STOP_FOR_DIRECT
    n=0
    while ubus -t 1 call usteer get_config >/dev/null 2>&1; do
        n=$((n + 1)); [ "$n" -lt 12 ] || die STALE_UBUS; sleep 1
    done
    LD_PRELOAD="$PRELOAD" /sbin/usteerd -c "$PASSIVE" >/tmp/a6-libc-direct.stdout 2>/tmp/a6-libc-direct.stderr &
    probe_pid=$!
    n=0
    until ubus -t 2 call usteer get_config >/tmp/a6-libc-direct-config 2>/dev/null; do
        kill -0 "$probe_pid" 2>/dev/null || die DIRECT_DAEMON_EXIT
        n=$((n + 1)); [ "$n" -lt 25 ] || die DIRECT_DAEMON_TIMEOUT; sleep 1
    done
    grep -Fq 'a6_guest_inject_libc.so' "/proc/$probe_pid/maps" || die DIRECT_PRELOAD_MAPS
    echo "RESULT LIBC_DIRECT_DAEMON PASS pid=$probe_pid"
    kill "$probe_pid" 2>/dev/null || :
    wait "$probe_pid" 2>/dev/null || :
    rm -f /tmp/a6-arm
    touch /tmp/a6-use-libc
    "$INIT" restart >/tmp/a6-libc-restart.out 2>/tmp/a6-libc-restart.err || die RESTART
    pid=$(pidof usteerd) || die NO_PID
    grep -Fq 'a6_guest_inject_libc.so' "/proc/$pid/maps" || die NOT_PRELOADED
    ubus -t 3 call usteer get_config >/tmp/a6-libc-initial || die UBUS
    echo "RESULT LIBC_PRELOADED_START PASS pid=$pid"
    ;;
rpc)
    [ -f /tmp/a6-use-libc ] || die NOT_SELECTED
    pid=$(pidof usteerd) || die NO_PID
    grep -Fq 'a6_guest_inject_libc.so' "/proc/$pid/maps" || die NOT_PRELOADED
    for spec in 'set_config strdup' 'update_config strdup' 'set_config calloc' 'update_config calloc'; do
        set -- $spec
        method=$1
        symbol=$2
        case "$method" in
            set_config) payload=$FULL ;;
            update_config) payload=$PARTIAL ;;
        esac
        ubus -t 3 call usteer set_config "$PASSIVE" >/dev/null || die BASELINE
        ubus -t 3 call usteer get_config >/tmp/a6-before || die BEFORE_CONFIG
        pid=$(pidof usteerd) || die BEFORE_PID
        rm -f /tmp/a6-arm /tmp/a6-trace
        printf '%s 1 libc-%s-%s-%s\n' "$symbol" "$method" "$symbol" "$$" >/tmp/a6-arm
        ubus -t 3 call usteer "$method" "$payload" >/tmp/a6-libc-out 2>/tmp/a6-libc-err
        rc=$?
        ubus -t 3 call usteer get_config >/tmp/a6-after || die AFTER_CONFIG
        echo "OBS LIBC_RPC method=$method symbol=$symbol rc=$rc pid=$pid"
        cat /tmp/a6-libc-out /tmp/a6-libc-err /tmp/a6-trace
        sha256sum /tmp/a6-before /tmp/a6-after
        [ "$rc" -ne 0 ] || die ACCEPTED_AFTER_OOM
        grep -q "^$symbol 1 FAIL pid=$pid$" /tmp/a6-trace || die FAULT_NOT_REACHED
        grep -q "^A6_CALLER module=/sbin/usteerd pid=$pid$" /tmp/a6-trace || die WRONG_CALLER
        cmp -s /tmp/a6-before /tmp/a6-after || die PROFILE_CHANGED
        [ "$(pidof usteerd)" = "$pid" ] || die PID_CHANGED
        [ ! -e /tmp/a6-arm ] || die ARM_NOT_CONSUMED
        ubus -t 3 call usteer "$method" "$payload" >/dev/null || die RECOVERY
        ubus -t 3 call usteer get_config | grep -q a6-test-ssid || die RECOVERY_STATE
        echo "RESULT LIVE_$method""_$symbol""_OOM_PASS pid=$pid"
    done
    ;;
calloc_a)
    [ -f /tmp/a6-use-libc ] || die NOT_SELECTED
    pid=$(pidof usteerd) || die NO_PID
    grep -Fq 'a6_guest_inject_libc.so' "/proc/$pid/maps" || die NOT_PRELOADED
    # First and later interface calloc_a call through pinned libubox.
    # A non-variadic libc calloc hook preserves __calloc_a's real ABI.
    for spec in 'set_config 1' 'set_config 2' 'update_config 1' 'update_config 2'; do
        set -- $spec
        method=$1
        ordinal=$2
        case "$method" in
            set_config) payload=$FULL ;;
            update_config) payload=$PARTIAL ;;
        esac
        ubus -t 3 call usteer set_config "$PASSIVE" >/dev/null || die A_BASELINE
        ubus -t 3 call usteer get_config >/tmp/a6-before || die A_BEFORE_CONFIG
        pid=$(pidof usteerd) || die A_BEFORE_PID
        rm -f /tmp/a6-arm /tmp/a6-trace
        printf 'calloc_a %s calloc-a-%s-%s-%s\n' "$ordinal" "$method" "$ordinal" "$" >/tmp/a6-arm
        ubus -t 3 call usteer "$method" "$payload" >/tmp/a6-calloc-a-out 2>/tmp/a6-calloc-a-err
        rc=$?
        ubus -t 3 call usteer get_config >/tmp/a6-after || die A_AFTER_CONFIG
        echo "OBS CALLOC_A_RPC method=$method ordinal=$ordinal rc=$rc pid=$pid"
        cat /tmp/a6-calloc-a-out /tmp/a6-calloc-a-err /tmp/a6-trace
        sha256sum /tmp/a6-before /tmp/a6-after
        [ "$rc" -ne 0 ] || die A_ACCEPTED_AFTER_OOM
        grep -q "^calloc_a $ordinal FAIL pid=$pid$" /tmp/a6-trace || die A_FAULT_NOT_REACHED
        grep -q "^A6_CALLER module=libubox symbol=__calloc_a pid=$pid$" /tmp/a6-trace || die A_WRONG_CALLEE
        cmp -s /tmp/a6-before /tmp/a6-after || die A_PROFILE_CHANGED
        [ "$(pidof usteerd)" = "$pid" ] || die A_PID_CHANGED
        [ ! -e /tmp/a6-arm ] || die A_ARM_NOT_CONSUMED
        ubus -t 3 call usteer "$method" "$payload" >/dev/null || die A_RECOVERY
        ubus -t 3 call usteer get_config | grep -q a6-test-ssid || die A_RECOVERY_STATE
        echo "RESULT LIVE_$method""_CALLOC_A_$ordinal""_OOM_PASS pid=$pid"
    done
    ;;
*) exit 2 ;;
esac
