#!/bin/sh
# Shared transaction engine. Source only from a trusted launcher.
# R: target root (empty for live); T: private persistent journal directory.
# apk_read, apk_change, verify_package, service_stop, service_start,
# service_restore_enabled, service_health, checkpoint are launcher functions.
# Caller holds exclusive lock for all mutating commands. Never source user data.
OLD_VERSION=usteer-ng-0.0.1-r1
NEW_VERSION=usteer-ng-0.1.0-r4
OLD_ELF=9cae5d8dcc9e06f5330732c78a73f077363386c8852fcd8a4db70919705561ec

tx_error() { printf 'ERROR: %s\n' "$*" >&2; return 1; }
tx_hash() { sha256sum "$1" | awk '{print $1}'; }
tx_atomic() {
    printf '%s\n' "$2" > "$1.tmp.$$" && mv -f "$1.tmp.$$" "$1" && sync
}
tx_state() { tx_atomic "$T/state" "$1" || return 1; printf 'STATE: %s\n' "$1"; }
tx_phase() { cat "$T/state" 2>/dev/null || echo NONE; }
tx_copy() {
    cp -p "$1" "$2.usteer-tmp" && mv -f "$2.usteer-tmp" "$2" && sync
}
tx_packages() {
    apk_read info -v > "$1.raw" && sort "$1.raw" > "$1" && rm -f "$1.raw"
}
tx_manifest() {
    # The launcher supplies the independently verified manifest digest.
    # Exactly these five files; never follow a path from an untrusted manifest.
    [ "$(tx_hash "$T/SHA256SUMS")" = "$(cat "$T/manifest.digest")" ] || return 1
    [ "$(wc -l < "$T/SHA256SUMS")" -eq 5 ] || return 1
    for n in baseline.apk candidate.apk key.pem baseline.elf candidate.elf; do
        [ -f "$T/$n" ] && [ ! -L "$T/$n" ] || return 1
        h="$(tx_hash "$T/$n")" || return 1
        grep -Fx "$h  $n" "$T/SHA256SUMS" >/dev/null || return 1
    done
    [ "$(cat "$T/baseline.elf")" = "$OLD_ELF" ] || return 1
    grep -Eq '^[a-f0-9]{64}$' "$T/candidate.elf" || return 1
    verify_package "$T/baseline.apk" && verify_package "$T/candidate.apk"
}
tx_backup_ok() {
    tx_manifest || return 1
    [ "$(wc -l < "$T/backup.sha256")" -eq 5 ] || return 1
    for n in config world init before enabled; do
        [ -f "$T/$n" ] && [ ! -L "$T/$n" ] || return 1
        h="$(tx_hash "$T/$n")" || return 1
        grep -Fx "$h  $n" "$T/backup.sha256" >/dev/null || return 1
    done
    case "$(cat "$T/enabled")" in 0|1) ;; *) return 1;; esac
    grep -Fx "$OLD_VERSION" "$T/before" >/dev/null || return 1
    ! grep -Fx "$NEW_VERSION" "$T/before" >/dev/null || return 1
    sed 's/^usteer-ng-0\.0\.1-r1$/usteer-ng-0.1.0-r4/' "$T/before" | sort > "$T/expected.check"
    cmp -s "$T/after" "$T/expected.check" || return 1
}
tx_prepare() {
    [ "$(tx_phase)" = NONE ] || return 1
    tx_manifest || return 1
    [ "$(tx_hash "$R/sbin/usteerd")" = "$OLD_ELF" ] || return 1
    [ ! -e "$R/etc/config/usteer.apk-new" ] || return 1
    [ ! -e "$R/etc/config/usteer.usteer-tmp" ] || return 1
    cp -p "$R/etc/config/usteer" "$T/config" &&
    cp -p "$R/etc/apk/world" "$T/world" &&
    cp -p "$R/etc/init.d/usteer" "$T/init" &&
    tx_packages "$T/before" || return 1
    grep -Fx "$OLD_VERSION" "$T/before" >/dev/null || return 1
    sed 's/^usteer-ng-0\.0\.1-r1$/usteer-ng-0.1.0-r4/' "$T/before" | sort > "$T/after"
    (cd "$T" && sha256sum config world init before enabled > backup.sha256) || return 1
    tx_backup_ok && tx_state PREPARED
}
tx_plan() {
    apk_change --simulate "$1" > "$T/plan" 2>&1 || { cat "$T/plan"; return 1; }
    cat "$T/plan"
    grep -Fx "(1/1) $2" "$T/plan" >/dev/null &&
    [ "$(grep -Ec '^\([0-9]+/[0-9]+\)' "$T/plan")" -eq 1 ]
}
tx_install() {
    [ "$(tx_phase)" = PREPARED ] || return 1
    tx_backup_ok && tx_packages "$T/current" &&
    cmp -s "$T/current" "$T/before" &&
    cmp -s "$R/etc/config/usteer" "$T/config" &&
    cmp -s "$R/etc/apk/world" "$T/world" &&
    cmp -s "$R/etc/init.d/usteer" "$T/init" &&
    [ "$(tx_hash "$R/sbin/usteerd")" = "$OLD_ELF" ] &&
    [ ! -e "$R/etc/config/usteer.apk-new" ] &&
    tx_plan "$T/candidate.apk" 'Upgrading usteer-ng (0.0.1-r1 -> 0.1.0-r4)' || return 1
    tx_state INSTALLING || return 1
    checkpoint before_apk || return 1
    service_stop || return 1
    apk_change "$T/candidate.apk" || return 1
    sync
    checkpoint after_apk || return 1
    tx_packages "$T/current" && cmp -s "$T/current" "$T/after" &&
    [ "$(tx_hash "$R/sbin/usteerd")" = "$(cat "$T/candidate.elf")" ] || return 1
    tx_copy "$T/config" "$R/etc/config/usteer" &&
    rm -f "$R/etc/config/usteer.apk-new" &&
    cp -p "$R/etc/apk/world" "$T/installed.world" &&
    cp -p "$R/etc/init.d/usteer" "$T/installed.init" && sync || return 1
    checkpoint after_config || return 1
    service_start && service_health candidate || return 1
    tx_state WAIT_CONFIRM
}
tx_confirm() {
    [ "$(tx_phase)" = WAIT_CONFIRM ] || return 1
    tx_backup_ok && tx_packages "$T/current" &&
    cmp -s "$T/current" "$T/after" &&
    cmp -s "$R/etc/config/usteer" "$T/config" &&
    cmp -s "$R/etc/apk/world" "$T/installed.world" &&
    cmp -s "$R/etc/init.d/usteer" "$T/installed.init" &&
    [ "$(tx_hash "$R/sbin/usteerd")" = "$(cat "$T/candidate.elf")" ] &&
    service_health candidate && service_restore_enabled || return 1
    tx_state CONFIRMED
}
tx_recover_inner() {
    manual="$1"
    phase="$(tx_phase)"
    case "$phase" in
        NONE|PREPARED|ROLLED_BACK) return 0 ;;
        CONFIRMED) [ "$manual" = manual ] || return 0 ;;
        INSTALLING|WAIT_CONFIRM|ROLLING_BACK|RECOVERY_FAILED) ;;
        *) return 1 ;;
    esac
    tx_backup_ok && tx_packages "$T/current" || return 1
    if cmp -s "$T/current" "$T/before"; then version=old
    elif cmp -s "$T/current" "$T/after"; then version=new
    else tx_error 'Unrelated package drift or inconsistent DB; no automatic restore'; return 1
    fi
    # If confirmed, a later manual rollback must not silently erase config/world edits.
    # Persist the guard before rollback; interruption can then resume safely.
    if [ "$phase" = CONFIRMED ]; then
        cmp -s "$R/etc/config/usteer" "$T/config" &&
        cmp -s "$R/etc/apk/world" "$T/installed.world" &&
        cmp -s "$R/etc/init.d/usteer" "$T/installed.init" || {
            tx_error 'Post-confirm changes detected; manual review required'; return 1;
        }
    fi
    tx_state ROLLING_BACK && service_stop || return 1
    if [ "$version" = new ]; then
        tx_plan "$T/baseline.apk" 'Downgrading usteer-ng (0.1.0-r4 -> 0.0.1-r1)' &&
        apk_change "$T/baseline.apk" || return 1
        sync
    fi
    checkpoint after_downgrade || return 1
    tx_packages "$T/current" && cmp -s "$T/current" "$T/before" &&
    [ "$(tx_hash "$R/sbin/usteerd")" = "$OLD_ELF" ] || return 1
    tx_copy "$T/config" "$R/etc/config/usteer" &&
    tx_copy "$T/init" "$R/etc/init.d/usteer" &&
    tx_copy "$T/world" "$R/etc/apk/world" &&
    rm -f "$R/etc/config/usteer.apk-new" &&
    service_restore_enabled || return 1
    service_start && service_health baseline || return 1
    tx_state ROLLED_BACK
}
tx_recover() {
    # Keep confirmed state on refusal; do not bypass the post-confirm guard on retry.
    initial="$(tx_phase)"
    if tx_recover_inner "$1"; then return 0; fi
    if [ "$initial" != CONFIRMED ] || [ "$(tx_phase)" = ROLLING_BACK ]; then
        tx_state RECOVERY_FAILED || :
    fi
    return 1
}
