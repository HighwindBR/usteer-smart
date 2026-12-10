#!/bin/sh
# Internal transaction journal for the r24 installer. No package or service
# commands here. Caller must own/protect the state directory and validate each
# real-world precondition; recording a transition is not evidence of one.
journal_boot() { cat /proc/sys/kernel/random/boot_id; }
journal_now() { awk '{print int($1)}' /proc/uptime; }

journal_transition() (
    set -eu
    umask 077
    [ "$#" -ge 2 ] && [ "$#" -le 3 ] || exit 2
    dir=$1 event=$2 duration=${3-}
    # duration is supplied only for arm; callers pass an empty third argument otherwise.
    case "$dir" in /*) ;; *) exit 2;; esac
    [ -d "$dir" ] && [ ! -L "$dir" ] || exit 2
    mkdir "$dir/.journal-lock" || exit 1
    release_lock=1
    trap 'if [ "$release_lock" -eq 1 ]; then rmdir "$dir/.journal-lock"; fi' 0
    boot=$(journal_boot) || exit 1
    now=$(journal_now) || exit 1
    [ "$event" = arm ] || [ -z "$duration" ] || exit 2
    [ ! -L "$dir/journal" ] || exit 2
    case "$boot" in ''|*[!a-zA-Z0-9-]*) exit 2;; esac
    case "$now" in ''|*[!0-9]*) exit 2;; esac
    [ "$now" -le 2147480000 ] || exit 2
    state=NONE armed_boot=- deadline=0
    if [ -e "$dir/journal" ]; then
        [ -f "$dir/journal" ] && [ ! -L "$dir/journal" ] || exit 2
        [ "$(wc -l <"$dir/journal")" -eq 1 ] || exit 2
        IFS=' ' read -r state armed_boot deadline extra <"$dir/journal" || exit 2
        [ -z "$extra" ] || exit 2
        case "$armed_boot" in ''|*[!a-zA-Z0-9-]*) exit 2;; esac
        case "$deadline" in ''|*[!0-9]*) exit 2;; esac
        [ "$deadline" -le 2147483647 ] || exit 2
    fi
    fresh=0
    if [ "$boot" = "$armed_boot" ] && [ "$now" -lt "$deadline" ]; then fresh=1; fi
    next=
    case "$state:$event" in
        NONE:stage) next=STAGED;;
        STAGED:arm)
            case "$duration" in ''|*[!0-9]*|0*) exit 2;; esac
            [ "$duration" -ge 30 ] && [ "$duration" -le 3600 ] || exit 2
            armed_boot=$boot; deadline=$((now+duration)); next=PENDING;;
        PENDING:begin_upgrade)
            [ "$fresh" -eq 1 ] || exit 1
            next=UPGRADE_INFLIGHT;;
        UPGRADE_INFLIGHT:upgrade_done)
            [ "$boot" = "$armed_boot" ] || exit 1
            next=CANDIDATE_READY;;
        CANDIDATE_READY:confirm)
            [ "$fresh" -eq 1 ] || exit 1
            next=CONFIRMED;;
        CANDIDATE_READY:rollback) next=RECOVERING; armed_boot=$boot;;
        CANDIDATE_READY:reconcile)
            [ "$fresh" -eq 0 ] || exit 1
            next=RECOVERING; armed_boot=$boot;;
        PENDING:reconcile)
            [ "$fresh" -eq 0 ] || exit 1
            next=NEEDS_LOCAL_RECOVERY;;
        UPGRADE_INFLIGHT:reconcile|RECOVERY_INFLIGHT:reconcile)
            # Caller invokes only after the worker is known gone/failed.
            next=NEEDS_LOCAL_RECOVERY;;
        RECOVERING:begin_recovery)
            # Recovery claim is persisted before any native APK operation.
            # A reboot at RECOVERING alone is a known pre-APK checkpoint.
            next=RECOVERY_INFLIGHT; armed_boot=$boot;;
        RECOVERY_INFLIGHT:recovery_apk_done)
            [ "$boot" = "$armed_boot" ] || exit 1
            next=RECOVERY_APK_DONE;;
        RECOVERY_APK_DONE:recovered) next=RECOVERED;;
        PENDING:failed|UPGRADE_INFLIGHT:failed|CANDIDATE_READY:failed|RECOVERING:failed|RECOVERY_INFLIGHT:failed|RECOVERY_APK_DONE:failed)
            next=NEEDS_LOCAL_RECOVERY;;
        *) exit 1;;
    esac
    [ ! -e "$dir/.journal-next" ] && [ ! -L "$dir/.journal-next" ] || exit 1
    # Do not depend on errexit: shell callers may use this function in if.
    # Preserve the lock after any uncertain persistence failure.
    release_lock=0
    printf '%s %s %s\n' "$next" "$armed_boot" "$deadline" >"$dir/.journal-next" || exit 1
    sync || exit 1
    mv "$dir/.journal-next" "$dir/journal" || exit 1
    sync || exit 1
    release_lock=1
    printf '%s\n' "$next"
)
