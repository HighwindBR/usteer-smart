#!/bin/sh
# Internal target snapshot helpers. Source only in an authorized, exclusive
# maintenance transaction. No standalone deployment interface.
# Inputs must be independently authenticated by the caller before staging.
old_name=usteer-ng-0.0.1-r1.apk
new_name=usteer-ng-0.2.0-r24.apk
target_apk() {
    local keys="$1/keys"
    shift
    apk --keys-dir "$keys" --repositories-file /dev/null --no-network --no-cache --force-non-repository "$@"
}

target_health() (
    set -eu
    out=$1
    n=0
    until pidof usteerd >/dev/null && ubus -t 3 call usteer get_config >"$out"; do
        n=$((n+1))
        [ "$n" -lt 30 ] || exit 1
        sleep 1
    done
    p=$(pidof usteerd) || exit 1
    case "$p" in ''|*[!0-9]*) exit 1;; esac
    /etc/init.d/usteer enabled || exit 1
    cmp -s "/proc/$p/exe" /sbin/usteerd || exit 1
    ubus -t 3 call usteer get_config >"$out" || exit 1
    [ -s "$out" ] || exit 1
    sleep 5
    [ "$(pidof usteerd)" = "$p" ] || exit 1
    cmp -s "/proc/$p/exe" /sbin/usteerd || exit 1
    ubus -t 3 call usteer get_config >"$out" || exit 1
    [ -s "$out" ] || exit 1
)
target_packages() (
    set -eu
    apk --no-network info -v >"$1.raw" || exit 1
    sort "$1.raw" >"$1" || exit 1
    rm "$1.raw" || exit 1
)
target_protected() (
    set -eu
    # Only fingerprints, no wireless/network/firewall/DNS configuration export.
    for f in wireless network firewall dhcp; do
        p=/etc/config/$f
        if [ -f "$p" ] && [ ! -L "$p" ]; then
            sha256sum "$p" || exit 1
        elif [ ! -e "$p" ] && [ ! -L "$p" ]; then
            printf 'absent %s\n' "$p" || exit 1
        else
            exit 1
        fi
    done
)
# Reuse the accepted 15-scalar passive contract from r24-passive-profile.
# The persistent profile is an input, never written by the installer.
target_passive_uci() (
    set -eu
    [ "$(uci -q get 'usteer.@usteer[0]')" = usteer ] || exit 1
    if uci -q get 'usteer.@usteer[1]' >/dev/null; then exit 1; fi
    changes=$(uci changes usteer) || exit 1
    [ -z "$changes" ] || exit 1
    for k in local_mode suppress_btm_query_replies; do
        value=$(uci -q get "usteer.@usteer[0].$k") || exit 1
        case "$value" in 1|on|true|yes|enabled) ;; *) exit 1;; esac
    done
    for k in assoc_steering probe_steering load_kick_enabled target_measurement_enabled; do
        value=$(uci -q get "usteer.@usteer[0].$k") || exit 1
        case "$value" in 0|off|false|no|disabled) ;; *) exit 1;; esac
    done
    for k in aggressiveness min_snr min_connect_snr initial_connect_delay band_steering_interval roam_scan_snr roam_trigger_snr link_measurement_interval load_balancing_threshold; do
        [ "$(uci -q get "usteer.@usteer[0].$k")" = 0 ] || exit 1
    done
    for k in aggressiveness_mac_list node_up_script; do
        if uci -q get "usteer.@usteer[0].$k" >/dev/null; then exit 1; fi
    done
)

target_passive_scalar() (
    value=$(jsonfilter -i "$1" -e "@.$2") || exit 1
    printf '%s\n' "$value" | grep -Exq "$3" || {
        printf 'FAIL passive effective key=%s\n' "$2" >&2
        exit 1
    }
)
target_passive_effective() (
    set -eu
    for k in local_mode suppress_btm_query_replies; do
        target_passive_scalar "$1" "$k" 'true|1' || exit 1
    done
    for k in assoc_steering probe_steering load_kick_enabled target_measurement_enabled; do
        target_passive_scalar "$1" "$k" 'false|0' || exit 1
    done
    for k in aggressiveness min_snr min_connect_snr initial_connect_delay band_steering_interval roam_scan_snr roam_trigger_snr link_measurement_interval load_balancing_threshold; do
        target_passive_scalar "$1" "$k" '0' || exit 1
    done
    # get_config omits absent node_up_script; reject a present field even
    # if empty, and require the override field to be absent or an empty array.
    if jsonfilter -i "$1" -e '@.node_up_script' >/dev/null 2>&1; then exit 1; fi
    if overrides=$(jsonfilter -i "$1" -e '@.aggressiveness_mac_list' 2>/dev/null); then
        [ "$(printf '%s' "$overrides" | tr -d '[:space:]')" = '[]' ] || exit 1
    fi
    echo 'PASS LAB_EFFECTIVE_PASSIVE_PROFILE'
)

target_stage() (
    set -eu
    umask 077
    [ "$#" -eq 5 ] || exit 2
    d=$1 src=$2 old_hash=$3 new_hash=$4 key_hash=$5
    case "$d" in /*) ;; *) exit 2;; esac
    for hash in "$old_hash" "$new_hash" "$key_hash"; do
        [ "${#hash}" -eq 64 ] || exit 2
        case "$hash" in *[!0-9a-f]*) exit 2;; esac
    done
    [ -d "$src" ] && [ ! -L "$src" ] || exit 1
    mkdir -m 700 "$d" || exit 1
    # A failed or interrupted stage remains incomplete; never reuse it.
    mkdir -m 700 "$d/keys" || exit 1
    for f in "$old_name" "$new_name" trust/lab-public.pem; do
        [ -f "$src/$f" ] && [ ! -L "$src/$f" ] || exit 1
    done
    cp "$src/$old_name" "$d/rollback.apk" || exit 1
    cp "$src/$new_name" "$d/candidate.apk" || exit 1
    cp "$src/trust/lab-public.pem" "$d/keys/lab-public.pem" || exit 1
    chmod 600 "$d/rollback.apk" "$d/candidate.apk" "$d/keys/lab-public.pem" || exit 1
    (
        cd "$d" || exit 1
        printf '%s  %s\n' "$old_hash" rollback.apk "$new_hash" candidate.apk "$key_hash" keys/lab-public.pem >inputs.sha256 || exit 1
        sha256sum -c inputs.sha256 || exit 1
    ) || exit 1
    target_apk "$d" verify "$d/rollback.apk" || exit 1
    target_apk "$d" verify "$d/candidate.apk" || exit 1
    printf '%s  %s\n' '9cae5d8dcc9e06f5330732c78a73f077363386c8852fcd8a4db70919705561ec' /sbin/usteerd | sha256sum -c || exit 1
    for f in /sbin/usteerd /etc/init.d/usteer /etc/config/usteer /etc/apk/world; do
        [ -f "$f" ] && [ ! -L "$f" ] || exit 1
    done
    cp -p /sbin/usteerd "$d/baseline.elf" || exit 1
    cp -p /etc/init.d/usteer "$d/baseline.init" || exit 1
    cp -p /etc/config/usteer "$d/baseline.config" || exit 1
    cp -p /etc/apk/world "$d/baseline.world" || exit 1
    side=/etc/config/usteer.apk-new
    if [ -f "$side" ] && [ ! -L "$side" ]; then
        cp -p "$side" "$d/baseline.sidecar" || exit 1
        echo present >"$d/sidecar.state" || exit 1
    elif [ ! -e "$side" ] && [ ! -L "$side" ]; then
        echo absent >"$d/sidecar.state" || exit 1
    else
        exit 1
    fi
    cp "$src/candidate-elf.sha256" "$d/candidate-elf.sha256" || exit 1
    target_packages "$d/baseline.packages" || exit 1
    grep -Fxq 'usteer-ng-0.0.1-r1' "$d/baseline.packages" || exit 1
    target_health "$d/baseline.effective" || exit 1
    # Reject a previously effective script, even if UCI no longer contains it.
    if jsonfilter -i "$d/baseline.effective" -e '@.node_up_script' >/dev/null 2>&1; then exit 1; fi
    target_protected >"$d/baseline.protected" || exit 1
    (
        cd "$d" || exit 1
        sha256sum baseline.elf baseline.init baseline.config baseline.world baseline.packages baseline.effective baseline.protected sidecar.state candidate-elf.sha256 >backup.sha256 || exit 1
        if [ -f baseline.sidecar ]; then sha256sum baseline.sidecar >>backup.sha256 || exit 1; fi
    ) || exit 1
    target_verify_baseline "$d" || exit 1
    sync || exit 1
    # This is a lab checkpoint; production closure, access, profile and
    # space budget are separate preconditions, not inferred from these copies.
    journal_transition "$d" stage || exit 1
)
target_verify_stage() (
    set -eu
    d=$1
    [ -d "$d/keys" ] && [ ! -L "$d/keys" ] || exit 1
    [ "$(find "$d/keys" -mindepth 1 -maxdepth 1 | wc -l)" -eq 1 ] || exit 1
    (cd "$d" && sha256sum -c inputs.sha256 && sha256sum -c backup.sha256) >/dev/null || exit 1
    target_apk "$d" verify "$d/rollback.apk" || exit 1
    target_apk "$d" verify "$d/candidate.apk" || exit 1
)
target_verify_baseline() (
    set -eu
    d=$1
    target_verify_stage "$d" || exit 1
    cmp -s "$d/baseline.elf" /sbin/usteerd || exit 1
    cmp -s "$d/baseline.init" /etc/init.d/usteer || exit 1
    cmp -s "$d/baseline.config" /etc/config/usteer || exit 1
    cmp -s "$d/baseline.world" /etc/apk/world || exit 1
    case "$(cat "$d/sidecar.state")" in
        present) cmp -s "$d/baseline.sidecar" /etc/config/usteer.apk-new || exit 1;;
        absent) [ ! -e /etc/config/usteer.apk-new ] && [ ! -L /etc/config/usteer.apk-new ] || exit 1;;
        *) exit 1;;
    esac
    target_packages "$d/current.packages" || exit 1
    cmp -s "$d/baseline.packages" "$d/current.packages" || exit 1
    target_health "$d/current.effective" || exit 1
    cmp -s "$d/baseline.effective" "$d/current.effective" || exit 1
    target_protected >"$d/current.protected" || exit 1
    cmp -s "$d/baseline.protected" "$d/current.protected" || exit 1
)

# Candidate readiness checks; expected ELF digest comes from the verified
# signed package extracted in the host lab. Not a production trust anchor.
target_verify_candidate() (
    set -eu
    d=$1
    target_verify_stage "$d" || exit 1
    expected=$(cat "$d/candidate-elf.sha256") || exit 1
    [ "${#expected}" -eq 64 ] || exit 1
    case "$expected" in *[!0-9a-f]*) exit 1;; esac
    printf '%s  %s\n' "$expected" /sbin/usteerd | sha256sum -c || exit 1
    target_packages "$d/current.packages" || exit 1
    grep -Fxq usteer-ng-0.2.0-r24 "$d/current.packages" || exit 1
    sed '/^usteer-ng-/d' "$d/baseline.packages" >"$d/base.other" || exit 1
    sed '/^usteer-ng-/d' "$d/current.packages" >"$d/current.other" || exit 1
    cmp "$d/base.other" "$d/current.other" || exit 1
    cmp "$d/baseline.config" /etc/config/usteer || exit 1
    target_health "$d/current.effective" || exit 1
    target_passive_uci || exit 1
    target_passive_effective "$d/current.effective" || exit 1
    target_protected >"$d/current.protected" || exit 1
    cmp "$d/baseline.protected" "$d/current.protected" || exit 1
)
