#!/bin/sh
# Shared supervisor. Caller defines T, LOCK, BOOT_ID, monotonic_now,
# tx_* and service functions. All state-changing tx calls hold fd 9.
ctl_lock() { exec 9>"$LOCK"; flock -n 9 || { exec 9>&-; return 1; }; }
ctl_unlock() { flock -u 9; exec 9>&-; }
ctl_pending() {
    case "$(tx_phase)" in INSTALLING|WAIT_CONFIRM|ROLLING_BACK) return 0;; *) return 1;; esac
}
ctl_worker() {
    # A stale request may never trigger an installation on a subsequent boot.
    [ "$(tx_phase)" = PREPARED ] &&
    [ "$(cat "$T/request-install" 2>/dev/null)" = "$BOOT_ID" ] || return 1
    rm -f "$T/request-install" "$T/request-confirm" "$T/request-rollback"
    if ! tx_install; then
        if ctl_pending; then tx_recover auto || return 1; fi
        return 1
    fi
    deadline=$(( $(monotonic_now) + CONFIRM_SECONDS ))
    tx_atomic "$T/deadline" "$deadline" && tx_atomic "$T/deadline.boot" "$BOOT_ID" || {
        tx_recover auto; return 1;
    }
    while [ "$(monotonic_now)" -lt "$deadline" ]; do
        if [ -f "$T/request-rollback" ]; then break; fi
        if [ -f "$T/request-confirm" ]; then
            if tx_confirm; then return 0; fi
            break
        fi
        sleep 1
    done
    tx_recover auto
}
ctl_tick() {
    # Lock is kernel-owned; a killed supervisor cannot leave a stale owner.
    ctl_lock || return 0
    if ctl_pending; then
        tx_recover auto || :
    elif [ "$(tx_phase)" = PREPARED ] && [ -f "$T/request-install" ]; then
        if [ "$(cat "$T/request-install")" = "$BOOT_ID" ]; then
            ctl_worker || :
        else
            rm -f "$T/request-install"
        fi
    fi
    ctl_unlock
}
ctl_queue() {
    ctl_lock || return 1
    rc=0
    if [ "$(tx_phase)" != PREPARED ] || [ -f "$T/request-install" ]; then rc=1
    else tx_atomic "$T/request-install" "$BOOT_ID" || rc=1
    fi
    ctl_unlock
    return "$rc"
}
ctl_confirm_request() {
    [ "$(tx_phase)" = WAIT_CONFIRM ] &&
    [ "$(cat "$T/deadline.boot" 2>/dev/null)" = "$BOOT_ID" ] &&
    [ "$(monotonic_now)" -lt "$(cat "$T/deadline")" ] &&
    tx_atomic "$T/request-confirm" "$BOOT_ID"
}
ctl_rollback() {
    if ctl_lock; then
        rc=0
        rm -f "$T/request-install"
        tx_recover manual || rc=1
        ctl_unlock
        return "$rc"
    fi
    # Do not race the active owner. Rollback takes precedence over confirmation
    # until the worker begins final confirmation.
    case "$(tx_phase)" in PREPARED|INSTALLING|WAIT_CONFIRM)
        tx_atomic "$T/request-rollback" "$BOOT_ID";;
        *) return 1;;
    esac
}
