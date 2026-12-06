#!/bin/sh
# W6x only. Install as root-owned files under /root/usteer-reliability.
set -eu
umask 077
export LC_ALL=C
PATH=/usr/sbin:/usr/bin:/sbin:/bin
HOME_DIR=/root/usteer-reliability
T="$HOME_DIR/transaction"
LOCK=/tmp/usteer-reliability.lock
HEART=/tmp/usteer-reliability.heartbeat
INIT=/etc/init.d/usteer
R=
CONFIRM_SECONDS=180
die() { echo "ERROR: $*" >&2; exit 1; }
[ "$(id -u)" = 0 ] || die 'root required'
[ -r /etc/openwrt_release ] || die 'OpenWrt required'
[ "$(cd "$(dirname "$0")" && pwd -P)" = "$HOME_DIR" ] || die 'Use the fixed private installation directory'
for cmd in apk flock sync jsonfilter ubus uci sha256sum pidof cmp; do
    command -v "$cmd" >/dev/null || die "Missing $cmd"
done
BOOT_ID="$(cat /proc/sys/kernel/random/boot_id)"
monotonic_now() { awk '{print int($1)}' /proc/uptime; }
. "$HOME_DIR/reliability-transaction.sh"
. "$HOME_DIR/reliability-controller.sh"
apk_read() { apk --no-network --no-cache --repositories-file /dev/null --keys-dir "$T/keys" "$@"; }
apk_change() { apk_read --force-non-repository add --no-scripts --no-commit-hooks "$@"; }
verify_package() {
    cmp -s "$T/key.pem" "$T/keys/usteer-smart.pem" &&
    apk --keys-dir "$T/keys" verify "$1"
}
checkpoint() { :; }
service_stop() {
    "$INIT" disable 9>&- && "$INIT" stop 9>&- || return 1
    j=0
    while pidof usteerd >/dev/null 2>&1; do
        [ "$j" -lt 15 ] || return 1
        j=$((j+1)); sleep 1
    done
}
service_start() { "$INIT" start 9>&-; }
service_restore_enabled() {
    if [ "$(cat "$T/enabled")" = 1 ]; then "$INIT" enable 9>&-; else "$INIT" disable 9>&-; fi
}
health_once() {
    "$INIT" status 9>&- >/dev/null 2>&1 && pidof usteerd >/dev/null || return 1
    ubus -t 3 call usteer get_config > "$T/runtime.now" || return 1
    cmp -s "$T/runtime.before" "$T/runtime.now" || return 1
    ubus -t 3 call usteer local_info > "$T/local.now" || return 1
    for n in 0 1; do
        grep -q "\"hostapd.phy$n-ap0\"" "$T/local.now" || return 1
        ubus -t 3 call "hostapd.phy$n-ap0" rrm_nr_list > "$T/neighbors$n.now" || return 1
        cmp -s "$T/neighbors$n.before" "$T/neighbors$n.now" || return 1
    done
    if [ "$1" = candidate ]; then
        ubus -t 3 call usteer get_diagnostics > "$T/diagnostics.now" || return 1
        [ "$(jsonfilter -i "$T/diagnostics.now" -e '@.version')" = 0.1.0-r4 ] &&
        [ "$(jsonfilter -i "$T/diagnostics.now" -e '@.schema_version')" = 1 ] || return 1
    fi
}
service_health() {
    j=0
    while [ "$j" -lt 30 ]; do
        if health_once "$1"; then return 0; fi
        j=$((j+1)); sleep 2
    done
    return 1
}
live_preflight() {
    grep -F "DISTRIB_RELEASE='25.12.6'" /etc/openwrt_release >/dev/null &&
    grep -F "DISTRIB_TARGET='mediatek/filogic'" /etc/openwrt_release >/dev/null || return 1
    [ "$(tx_hash /sbin/usteerd)" = "$OLD_ELF" ] || return 1
    [ -z "$(uci changes usteer)" ] || return 1
    "$INIT" enabled 9>&- && "$INIT" status 9>&- || return 1
    [ "$(uci -q get 'usteer.@usteer[0].aggressiveness')" = 1 ] || return 1
    [ "$(uci -q get 'usteer.@usteer[0].local_mode')" = 1 ] || return 1
    for k in assoc_steering probe_steering min_connect_snr min_snr load_kick_enabled roam_scan_snr roam_trigger_snr; do
        [ "$(uci -q get "usteer.@usteer[0].$k")" = 0 ] || return 1
    done
    ! uci -q get 'usteer.@usteer[0].aggressiveness_mac_list' >/dev/null || return 1
}
prepare() {
    [ ! -e "$T" ] || die 'Journal already exists; do not overwrite'
    live_preflight || die 'Live preflight failed'
    src="$(cd "$1" && pwd -P)"
    echo "$2" | grep -Eq '^[a-f0-9]{64}$' || die 'Expected independent manifest SHA-256'
    mkdir -m 700 "$T"
    for n in baseline.apk candidate.apk key.pem baseline.elf candidate.elf SHA256SUMS; do
        [ -f "$src/$n" ] && [ ! -L "$src/$n" ] || die "Invalid bundle file $n"
        cp "$src/$n" "$T/$n"
    done
    mkdir -m 700 "$T/keys"
    cp "$T/key.pem" "$T/keys/usteer-smart.pem"
    tx_atomic "$T/manifest.digest" "$2"
    tx_atomic "$T/enabled" 1
    ubus -t 3 call usteer get_config > "$T/runtime.before"
    for n in 0 1; do ubus -t 3 call "hostapd.phy$n-ap0" rrm_nr_list > "$T/neighbors$n.before"; done
    health_once baseline || die 'Initial runtime or radio check failed'
    tx_prepare || die 'Preparation failed; inspect journal, no live package change'
    tx_plan "$T/candidate.apk" 'Upgrading usteer-ng (0.0.1-r1 -> 0.1.0-r4)' || die 'Unexpected plan'
    echo 'PASS: prepared persistent backup; no package or service changed'
}
check_prepared() {
    [ "$(tx_phase)" = PREPARED ] &&
    live_preflight && tx_backup_ok && tx_packages "$T/current" &&
    cmp -s "$T/current" "$T/before" &&
    cmp -s /etc/apk/world "$T/world" &&
    cmp -s /etc/config/usteer "$T/config" &&
    cmp -s /etc/init.d/usteer "$T/init" &&
    health_once baseline &&
    tx_plan "$T/candidate.apk" 'Upgrading usteer-ng (0.0.1-r1 -> 0.1.0-r4)'
}
isolated() {
    check_prepared || return 1
    lab="$(mktemp -d /tmp/w6x-rel-lab.XXXXXX)"
    (
        trap 'rm -rf "$lab"' EXIT
        test -s /lib/apk/db/installed || exit 1
        root="$lab/root"; journal="$lab/journal"
        mkdir -p "$root/lib/apk/db" "$root/lib/apk/packages" "$root/etc/apk" "$root/etc/config" "$root/etc/init.d" "$root/sbin" "$journal" || exit 1
        for p in /lib/apk/db/* /lib/apk/packages/usteer-ng.*; do
            [ -f "$p" ] || continue
            [ ! -L "$p" ] || exit 1
            [ "$(basename "$p")" != lock ] || continue
            cp -p "$p" "$root$(dirname "$p")/" || exit 1
        done
        cp -p /etc/apk/world "$root/etc/apk/world" || exit 1
        if [ -f /etc/apk/arch ]; then cp -p /etc/apk/arch "$root/etc/apk/arch" || exit 1; fi
        cp -p /etc/config/usteer "$root/etc/config/usteer" || exit 1
        cp -p "$INIT" "$root/etc/init.d/usteer" || exit 1
        cp -p /sbin/usteerd "$root/sbin/usteerd" || exit 1
        for n in baseline.apk candidate.apk key.pem baseline.elf candidate.elf SHA256SUMS manifest.digest enabled; do cp "$T/$n" "$journal/$n" || exit 1; done
        mkdir "$journal/keys" && cp "$T/keys/usteer-smart.pem" "$journal/keys/" || exit 1
        mkdir -p "$root/etc/apk/keys" && cp "$journal/keys/usteer-smart.pem" "$root/etc/apk/keys/" || exit 1
        R="$root"; T="$journal"
        # apk 3.0.5 uses openat(root_fd, keys_dir): no leading slash for cloned roots.
        # verify_package uses the absolute external journal path without --root.
        apk_read() { apk --root "$R" --no-network --no-cache --repositories-file /dev/null --keys-dir etc/apk/keys "$@"; }
        service_stop() { :; }; service_start() { :; }; service_restore_enabled() { :; }; service_health() { :; }
        tx_prepare && tx_install && tx_confirm && tx_recover manual &&
        [ "$(tx_phase)" = ROLLED_BACK ] || exit 1
    ) || return 1
    check_prepared || return 1
    tx_atomic "$T/isolated.pass" "$(tx_hash "$T/backup.sha256")"
    echo 'PASS: isolated real DB upgrade and rollback; live state unchanged'
}
monitor() {
    # procd starts this independent service at boot and respawns on failure.
    while :; do
        printf '%s %s\n' "$BOOT_ID" "$(monotonic_now)" > "$HEART.tmp.$$"
        mv -f "$HEART.tmp.$$" "$HEART"
        if [ -d "$T" ]; then ctl_tick; fi
        sleep 2
    done
}
case "$1" in
    --monitor) monitor;;
    --prepare)
        [ "$#" -eq 3 ] || die 'Usage: --prepare BUNDLE MANIFEST_SHA256'
        ctl_lock || die 'Busy'; prepare "$2" "$3"; ctl_unlock;;
    --check)
        ctl_lock || die 'Busy'; check_prepared || die 'Check failed'; ctl_unlock; echo 'PASS: preflight';;
    --test-isolated)
        ctl_lock || die 'Busy'; isolated || die 'Isolated test failed'; ctl_unlock;;
    --install)
        # Never launch until independent monitor and real-DB test have passed.
        read -r hb ht < "$HEART" || die 'Monitor unavailable'
        [ "$hb" = "$BOOT_ID" ] && [ "$(( $(monotonic_now) - ht ))" -le 10 ] || die 'Monitor stale'
        ctl_lock || die 'Busy'
        check_prepared && [ "$(cat "$T/isolated.pass")" = "$(tx_hash "$T/backup.sha256")" ] || die 'Required preflight or isolated test missing'
        [ ! -f "$T/request-install" ] || die 'Already queued'
        tx_atomic "$T/request-install" "$BOOT_ID"
        ctl_unlock
        echo 'Installation queued; inspect --status';;
    --status)
        echo "STATE: $(tx_phase)"
        if [ "$(tx_phase)" = WAIT_CONFIRM ] && [ "$(cat "$T/deadline.boot" 2>/dev/null || :)" = "$BOOT_ID" ]; then
            echo "Remaining seconds: $(( $(cat "$T/deadline") - $(monotonic_now) ))"
        fi
        for n in runtime.now diagnostics.now plan; do [ ! -f "$T/$n" ] || echo "Evidence: $T/$n"; done;;
    --confirm) ctl_confirm_request || die 'Not waiting for confirmation'; echo 'Confirmation requested; verify --status';;
    --rollback) ctl_rollback || die 'Rollback refused or failed; inspect state';;
    --recover|--boot-recover)
        ctl_lock || die 'Busy'; tx_recover auto || die 'Recovery refused or failed'; ctl_unlock;;
    *) die 'Usage: --prepare BUNDLE SHA256 | --check | --test-isolated | --install | --status | --confirm | --rollback | --recover';;
esac
