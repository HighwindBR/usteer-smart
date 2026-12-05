#!/bin/sh
# W6x laboratory baseline transaction. Review before running as root.
set -eu
umask 077
export LC_ALL=C
OLD=usteer-2025.10.04~1d6524c6-r1.apk
NEW=usteer-ng-0.0.1-r1.apk
OLDHASH=c0852a30f8caddb3bb787f3ce03537ecfa1c5f31e4e4e5adbe58f863efcd9254
NEWHASH=bfb4a9e64ae769dad1ca0ba934eacc128a860528294e4e5a1b472ea59131549c
OLD_ELF=deb5faa68eb60d924d575b44cdd4123a7b9ca5a7b5a95e3069ffe375ed86cc71
NEW_ELF=9cae5d8dcc9e06f5330732c78a73f077363386c8852fcd8a4db70919705561ec
INIT=/etc/init.d/usteer
die() { echo "ERROR: $*" >&2; exit 1; }
hashcheck() { printf '%s  %s\n' "$1" "$2" | sha256sum -c -; }
atomic_text() { printf '%s\n' "$2" > "$1.tmp.$$" && mv -f "$1.tmp.$$" "$1"; }
state() { atomic_text "$S/state" "$1" || return 1; echo "STATE: $1"; }
readstate() { cat "$S/state" 2>/dev/null || echo unknown; }
now() { awk '{print int($1)}' /proc/uptime; }
pkglist() { apk info -v > "$1.raw" && sort "$1.raw" > "$1" && rm -f "$1.raw"; }
# Only the two pinned package files may be passed by the functions below.
apk_local() {
    apk --no-network --no-cache --repositories-file /dev/null \
        --allow-untrusted --force-non-repository add \
        --no-scripts --no-commit-hooks "$@"
}
plan() {
    p="$1"; remove="$2"; add="$3"; shift 3
    apk_local --simulate "$@" > "$p" 2>&1 || { cat "$p"; return 1; }
    cat "$p"
    grep -Fx "(1/2) Purging $remove" "$p" &&
    grep -Fx "(2/2) Installing $add" "$p" &&
    [ "$(grep -Ec '^\([0-9]+/[0-9]+\)' "$p")" -eq 2 ]
}
restore_file() {
    src="$1"; dst="$2"
    cp -p "$src" "$dst.usteer-smart-tmp" && mv -f "$dst.usteer-smart-tmp" "$dst"
}
restore_enabled() {
    if [ "$(cat "$B/service-enabled")" = 1 ]; then "$INIT" enable; else "$INIT" disable; fi
}
backup_check() {
    (cd "$B" && sha256sum -c SHA256SUMS) || return 1
    hashcheck "$OLDHASH" "$B/$OLD" || return 1
    hashcheck "$NEWHASH" "$B/$NEW" || return 1
    hashcheck "$OLD_ELF" "$B/usteerd" || return 1
    case "$(cat "$B/service-enabled")" in 0|1) ;; *) return 1;; esac
}
stage_config() {
    d="$1"
    # -P sets CLI_FLAG_NOCOMMIT; -t changes the savedir without disabling commit.
    # Refuse pending live UCI deltas before preparing the independent copy.
    pending="$(uci changes usteer)" || return 1
    [ -z "$pending" ] || die "Pending live UCI changes; review before staging"
    mkdir -p "$d/uci-delta" "$d/verify-delta"
    cp -p "$B/usteer.config" "$d/usteer"
    uci -c "$d" -t "$d/uci-delta" batch <<'EOF'
set usteer.@usteer[0].aggressiveness='1'
set usteer.@usteer[0].band_steering_signal_threshold='5'
set usteer.@usteer[0].band_steering_interval='120000'
set usteer.@usteer[0].band_steering_min_snr='-60'
set usteer.@usteer[0].link_measurement_interval='60000'
set usteer.@usteer[0].steer_reject_timeout='300000'
set usteer.@usteer[0].local_mode='1'
set usteer.@usteer[0].assoc_steering='0'
set usteer.@usteer[0].probe_steering='0'
set usteer.@usteer[0].min_connect_snr='0'
set usteer.@usteer[0].min_snr='0'
set usteer.@usteer[0].load_kick_enabled='0'
set usteer.@usteer[0].roam_scan_snr='0'
set usteer.@usteer[0].roam_trigger_snr='0'
set usteer.@usteer[0].initial_connect_delay='0'
set usteer.@usteer[0].roam_trigger_interval='60000'
set usteer.@usteer[0].signal_diff_threshold='0'
commit usteer
EOF
    # No inherited per-MAC override may enable stronger policies.
    if uci -c "$d" -t "$d/uci-delta" -q get 'usteer.@usteer[0].aggressiveness_mac_list' >/dev/null; then
        uci -c "$d" -t "$d/uci-delta" delete 'usteer.@usteer[0].aggressiveness_mac_list'
        uci -c "$d" -t "$d/uci-delta" commit usteer
    fi
    # Verify the on-disk file using a second, empty savedir, not the editing cursor.
    [ -z "$(uci -c "$d" -t "$d/uci-delta" changes usteer)" ] || die "Uncommitted staged UCI changes"
    for pair in aggressiveness:1 band_steering_signal_threshold:5 band_steering_interval:120000 band_steering_min_snr:-60 link_measurement_interval:60000 steer_reject_timeout:300000 local_mode:1 assoc_steering:0 probe_steering:0 min_connect_snr:0 min_snr:0 load_kick_enabled:0 roam_scan_snr:0 roam_trigger_snr:0 initial_connect_delay:0 roam_trigger_interval:60000 signal_diff_threshold:0; do
        key="${pair%%:*}"; value="${pair#*:}"
        actual="$(uci -c "$d" -t "$d/verify-delta" get "usteer.@usteer[0].$key")" || return 1
        [ "$actual" = "$value" ] || die "Persisted UCI $key=$actual expected $value"
        grep -Eq "^[[:space:]]*option[[:space:]]+$key[[:space:]]+'?$value'?[[:space:]]*$" "$d/usteer" || die "Missing physical UCI option $key"
    done
    [ "$(uci -c "$d" -t "$d/verify-delta" get 'usteer.@usteer[0].ssid_list')" = "$(uci get 'usteer.@usteer[0].ssid_list')" ] || die "SSID list changed"
    if uci -c "$d" -t "$d/verify-delta" -q get 'usteer.@usteer[0].aggressiveness_mac_list' >/dev/null; then
        die "Unexpected per-station aggressiveness override"
    fi
    cmp -s "$B/usteer.config" /etc/config/usteer
    echo 'PASS: staged UCI persisted and independently verified'
}
check() {
    backup_check
    hashcheck "$OLD_ELF" /sbin/usteerd
    cmp -s "$B/usteer.config" /etc/config/usteer || die "UCI changed since backup"
    cmp -s "$B/apk-world" /etc/apk/world || die "World changed since backup"
    [ ! -e /etc/config/usteer.apk-new ] || die "Existing usteer.apk-new; review before proceeding"
    "$INIT" status
    command -v nohup >/dev/null
    command -v jsonfilter >/dev/null
    command -v pidof >/dev/null
    command -v uci >/dev/null
    T="$(mktemp -d /tmp/usteer-check.XXXXXX)"
    trap 'rm -rf "$T"' EXIT
    pkglist "$T/live"
    sort "$B/installed-packages.txt" > "$T/saved"
    cmp -s "$T/live" "$T/saved" || die "Installed packages changed since backup"
    stage_config "$T/stage"
    if command -v diff >/dev/null 2>&1; then
        echo '=== STAGED UCI DIFF ==='
        diff -u "$B/usteer.config" "$T/stage/usteer" || :
    else
        echo '=== STAGED UCI (diff unavailable) ==='
        uci -c "$T/stage" -t "$T/stage/uci-delta" show usteer
    fi
    echo '=== PHYSICAL STAGED UCI ==='
    cat "$T/stage/usteer"
    echo '=== LIVE SIMULATION (NO CHANGES) ==='
    plan "$T/install.plan" "usteer (2025.10.04~1d6524c6-r1)" "usteer-ng (0.0.1-r1)" "$B/$NEW" || die "Unexpected plan"
    echo 'PASS: live preflight; no package or configuration changed'
    rm -rf "$T"
    trap - EXIT
}
neighbors_ok() {
    for n in 0 1; do
        ubus -t 3 call "hostapd.phy$n-ap0" rrm_nr_list > "$S/neighbors$n.now" || return 1
        cmp -s "$S/neighbors$n.now" "$B/neighbors-radio$n.json" || return 1
    done
}
health() {
    want="$1"
    "$INIT" status >/dev/null 2>&1 || return 1
    ubus -t 3 call usteer get_config > "$S/runtime.now" || return 1
    if [ "$want" = new ]; then
        for pair in aggressiveness:1 band_steering_signal_threshold:5 band_steering_interval:120000 band_steering_min_snr:-60 link_measurement_interval:60000 steer_reject_timeout:300000 local_mode:true assoc_steering:false min_snr:0 min_connect_snr:0 load_kick_enabled:false roam_scan_snr:0 roam_trigger_snr:0 initial_connect_delay:0; do
            k="${pair%%:*}"; v="${pair#*:}"
            actual="$(jsonfilter -i "$S/runtime.now" -e "@.$k")" || return 1
            [ "$actual" = "$v" ] || { echo "Unexpected runtime $k=$actual (expected $v)"; return 1; }
        done
        expected="$(uci -q get 'usteer.@usteer[0].ssid_list')" || return 1
        [ "$(jsonfilter -i "$S/runtime.now" -e '@.ssid_list[0]')" = "$expected" ] || return 1
        [ -z "$(jsonfilter -i "$S/runtime.now" -e '@.aggressiveness_mac_list[0]')" ] || return 1
    fi
    ubus -t 3 call usteer local_info > "$S/local-info.now" || return 1
    grep -q '"hostapd.phy0-ap0"' "$S/local-info.now" || return 1
    grep -q '"hostapd.phy1-ap0"' "$S/local-info.now" || return 1
    neighbors_ok
}
wait_health() {
    i=0
    while [ "$i" -lt 10 ]; do
        if health "$1"; then return 0; fi
        i=$((i+1)); sleep 2
    done
    return 1
}
stop_service() {
    "$INIT" disable && "$INIT" stop || return 1
    i=0
    while pidof usteerd >/dev/null 2>&1; do
        [ "$i" -lt 10 ] || return 1
        i=$((i+1)); sleep 1
    done
}
# Only this worker performs transactions. Requests are files, not signals.
await_decision() {
    deadline=$(( $(now) + $1 ))
    atomic_text "$S/deadline" "$deadline" || return 1
    state WAIT_CONFIRM || return 1
    while [ "$(now)" -lt "$deadline" ]; do
        [ ! -f "$S/request-rollback" ] || return 1
        [ ! -f "$S/request-confirm" ] || return 0
        sleep 1
    done
    return 1
}
rollback() {
    state ROLLING_BACK || return 1
    backup_check || return 1
    stop_service || return 1
    if apk info -e usteer-ng >/dev/null 2>&1; then
        plan "$S/rollback.plan" "usteer-ng (0.0.1-r1)" "usteer (2025.10.04~1d6524c6-r1)" "$B/$OLD" '!usteer-ng' || return 1
        apk_local "$B/$OLD" '!usteer-ng' || return 1
    fi
    hashcheck "$OLD_ELF" /sbin/usteerd || return 1
    restore_file "$B/usteer.config" /etc/config/usteer || return 1
    restore_file "$B/usteer.init" "$INIT" || return 1
    restore_file "$B/apk-world" /etc/apk/world || return 1
    rm -f /etc/config/usteer.apk-new || return 1
    pkglist "$S/restored.packages" || return 1
    cmp -s "$S/original.packages" "$S/restored.packages" || return 1
    "$INIT" start || return 1
    restore_enabled || return 1
    wait_health old || return 1
    state ROLLED_BACK
}
worker() {
    # Before touching live state, failures must not restore a stale backup.
    armed=0
    trap 'rc=$?; trap - EXIT; if [ "$(readstate)" != CONFIRMED ]; then if [ "$armed" = 1 ]; then if rollback; then :; else state ROLLBACK_FAILED; fi; else state PRECHECK_FAILED; fi; fi; exit "$rc"' EXIT
    trap 'exit 1' HUP INT TERM
    state PRECHECK
    backup_check
    hashcheck "$OLD_ELF" /sbin/usteerd
    cmp -s "$B/apk-world" /etc/apk/world
    cmp -s "$B/usteer.config" /etc/config/usteer
    pkglist "$S/current.packages"
    cmp -s "$S/original.packages" "$S/current.packages"
    plan "$S/install.plan" "usteer (2025.10.04~1d6524c6-r1)" "usteer-ng (0.0.1-r1)" "$B/$NEW"
    [ ! -f "$S/request-rollback" ]
    [ ! -e /etc/config/usteer.apk-new ]
    armed=1
    state INSTALLING
    stop_service
    # Both package lifecycle scripts and commit hooks are suppressed.
    apk_local "$B/$NEW"
    hashcheck "$NEW_ELF" /sbin/usteerd
    restore_file "$S/stage/usteer" /etc/config/usteer
    cmp -s "$S/stage/usteer" /etc/config/usteer
    [ "$(uci -q get 'usteer.@usteer[0].aggressiveness')" = 1 ]
    rm -f /etc/config/usteer.apk-new
    pkglist "$S/current.packages"
    cmp -s "$S/expected.packages" "$S/current.packages"
    cp -p /etc/apk/world "$S/installed.world"
    "$INIT" start
    wait_health new
    echo 'Ready for explicit confirmation; otherwise automatically roll back.'
    await_decision 180 || exit 1
    [ ! -f "$S/request-rollback" ] || exit 1
    health new
    cmp -s "$S/installed.world" /etc/apk/world
    cmp -s "$S/stage/usteer" /etc/config/usteer
    restore_enabled
    state CONFIRMED
}
watchdog_test() {
    T="$(mktemp -d /tmp/usteer-watchdog.XXXXXX)"
    trap 'rm -rf "$T"' EXIT
    cp "$0" "$T/worker.sh"
    for mode in timeout confirm rollback; do
        S="$T/$mode"; mkdir "$S"
        nohup sh "$T/worker.sh" --fixture "$S" > "$S/log" 2>&1 </dev/null &
        child=$!
        i=0
        while [ "$(readstate)" != WAIT_CONFIRM ]; do
            [ "$i" -lt 8 ] || die "Fixture worker did not start"
            i=$((i+1)); sleep 1
        done
        case "$mode" in
            confirm) : > "$S/request-confirm"; want=CONFIRMED ;;
            rollback) : > "$S/request-rollback"; want=ROLLED_BACK ;;
            timeout) want=ROLLED_BACK ;;
        esac
        wait "$child" || die "Fixture worker failed"
        cat "$S/log"
        [ "$(readstate)" = "$want" ] || die "Fixture $mode failed"
        echo "PASS: detached $mode decision"
    done
    echo 'PASS: watchdog decision logic only; no live changes'
}
[ "$#" -eq 2 ] || die "Usage: sh $0 --check|--test-watchdog|--install|--status|--confirm|--rollback BACKUP_DIR"
[ "$(id -u)" = 0 ] || die "Run as root on OpenWrt"
case "$1" in
    --fixture)
        S="$2"
        if await_decision 4; then state CONFIRMED; else state ROLLED_BACK; fi
        exit 0 ;;
    --worker)
        S="$(cd "$2" && pwd -P)"
        B="$(dirname "$S")"
        [ "$S" = "$B/baseline-transaction" ] || die "Invalid transaction path"
        worker
        exit 0 ;;
esac
B="$(cd "$2" && pwd -P)"
S="$B/baseline-transaction"
case "$1" in
    --check) check ;;
    --test-watchdog) watchdog_test ;;
    --install)
        check
        mkdir "$S" || die "Transaction already exists; inspect --status"
        cp "$0" "$S/installer.sh"
        stage_config "$S/stage"
        pkglist "$S/original.packages"
        sed '/^usteer-2025\.10\.04~1d6524c6-r1$/d' "$S/original.packages" > "$S/expected.raw"
        echo usteer-ng-0.0.1-r1 >> "$S/expected.raw"
        sort "$S/expected.raw" > "$S/expected.packages"
        state STARTING
        nohup sh "$S/installer.sh" --worker "$S" > "$S/transaction.log" 2>&1 </dev/null &
        atomic_text "$S/pid" "$!"
        echo "Detached worker launched. Use --status, then --confirm or --rollback."
        ;;
    --status)
        [ -d "$S" ] || die "No transaction"
        echo "STATE: $(readstate)"
        if [ -f "$S/deadline" ] && [ "$(readstate)" = WAIT_CONFIRM ]; then
            remaining=$(( $(cat "$S/deadline") - $(now) ))
            [ "$remaining" -ge 0 ] || remaining=0
            echo "Seconds remaining: $remaining"
        fi
        [ ! -f "$S/transaction.log" ] || tail -n 40 "$S/transaction.log"
        ;;
    --confirm)
        [ "$(readstate)" = WAIT_CONFIRM ] || die "Not waiting for confirmation"
        kill -0 "$(cat "$S/pid")" 2>/dev/null || die "Worker not running"
        : > "$S/request-confirm"
        echo "Confirmation requested; verify final state with --status"
        ;;
    --rollback)
        case "$(readstate)" in STARTING|PRECHECK|INSTALLING|WAIT_CONFIRM) ;; *) die "No pending transaction; this mode only aborts a pending installation";; esac
        kill -0 "$(cat "$S/pid")" 2>/dev/null || die "Worker not running"
        : > "$S/request-rollback"
        echo "Rollback requested; verify final state with --status"
        ;;
    *) die "Unknown option" ;;
esac
