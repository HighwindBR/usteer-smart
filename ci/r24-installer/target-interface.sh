#!/bin/sh
# Unified native interface in the disposable no-NIC guest only.
# Production apply, confirmation and local rescue remain unavailable.
set -eu
[ "$(uname -m)" = aarch64 ]
tr '\000' ' ' </proc/device-tree/model | grep -qi virt
grep -E '^/dev/vda /mnt/lab ext4 ro[, ]' /proc/mounts >/dev/null
[ -f /mnt/lab/APK_GUEST_LAB_ONLY ]
S=/root/r24-native-installer-lab
d="$S/active"
. /mnt/lab/transaction.sh
. /mnt/lab/target-stage.sh
umask 077
[ "$#" -ge 1 ] || exit 2
op=$1
shift
# Never rely on errexit for argument or approval checks. A failed first
# command of an AND-list is exempt from errexit.
require_approval() {
    expected=$1
    shift
    [ "$#" -eq 1 ] || exit 3
    [ "$1" = "$expected" ] || exit 3
}
verify_transfer() (
    cd /mnt/lab
    sha256sum -c verified-target.sha256
)
verify_copied_transfer() (
    set -eu
    verify_transfer || exit 1
    for entry in "$old_name:rollback.apk" "$new_name:candidate.apk" "trust/lab-public.pem:keys/lab-public.pem" "candidate-elf.sha256:candidate-elf.sha256"; do
        source=${entry%%:*}
        destination=${entry#*:}
        expected=$(awk -v name="$source" '$2 == name {print $1}' /mnt/lab/verified-target.sha256)
        [ "${#expected}" -eq 64 ] || exit 1
        printf '%s  %s\n' "$expected" "$d/$destination" | sha256sum -c || exit 1
    done
)
state() {
    [ -f "$d/journal" ] && [ ! -L "$d/journal" ] || return 1
    IFS=' ' read -r current boot deadline extra <"$d/journal" || return 1
    [ -z "$extra" ] || return 1
    case "$current" in
        STAGED|PENDING|UPGRADE_INFLIGHT|CANDIDATE_READY|CONFIRMED|RECOVERING|RECOVERY_INFLIGHT|RECOVERY_APK_DONE|RECOVERED|NEEDS_LOCAL_RECOVERY) ;;
        *) return 1;;
    esac
    printf '%s\n' "$current"
}
# Local inspection only: never change the active journal, package set, UCI,
# services or persistent backups. Reuse verification in private RAM scratch.
inspect_recovery() (
    set -eu
    [ "$(state)" = NEEDS_LOCAL_RECOVERY ] || exit 3
    [ "$(wc -l <"$d/journal")" -eq 1 ] || exit 4
    before=$(cat "$d/journal") || exit 4
    [ ! -e "$d/.journal-lock" ] && [ ! -L "$d/.journal-lock" ] || exit 4
    [ ! -e "$d/.journal-next" ] && [ ! -L "$d/.journal-next" ] || exit 4
    # Quiescence is a lab prerequisite, not external-writer exclusion.
    [ -f "$d/watchdog.pid" ] && [ ! -L "$d/watchdog.pid" ] || exit 4
    pid=$(cat "$d/watchdog.pid") || exit 4
    case "$pid" in ''|0|*[!0-9]*) exit 4;; esac
    if kill -0 "$pid" 2>/dev/null; then exit 4; fi
    printf '%s\n' 'state=NEEDS_LOCAL_RECOVERY' 'automatic_mutation=false' 'installation_authorized=false'
    verify_copied_transfer >/dev/null || {
        echo 'observation=UNVERIFIED_INPUTS'
        exit 4
    }
    scratch=$(mktemp -d /tmp/r24-recovery-inspect.XXXXXX) || exit 4
    trap 'rm -rf "$scratch"' 0
    mkdir -m 700 "$scratch/keys" || exit 4
    for f in rollback.apk candidate.apk inputs.sha256 backup.sha256 baseline.elf baseline.init baseline.config baseline.world baseline.packages baseline.effective baseline.protected sidecar.state candidate-elf.sha256 keys/lab-public.pem; do
        [ -f "$d/$f" ] && [ ! -L "$d/$f" ] || exit 4
        cp -p "$d/$f" "$scratch/$f" || exit 4
    done
    if [ -f "$d/baseline.sidecar" ] && [ ! -L "$d/baseline.sidecar" ]; then
        cp -p "$d/baseline.sidecar" "$scratch/baseline.sidecar" || exit 4
    elif [ -e "$d/baseline.sidecar" ] || [ -L "$d/baseline.sidecar" ]; then
        exit 4
    fi
    target_verify_stage "$scratch" >/dev/null 2>&1 || {
        echo 'observation=UNVERIFIED_INPUTS'
        exit 4
    }
    if target_verify_baseline "$scratch" >/dev/null 2>&1; then
        observation=BASELINE_MATCH_LAB
    else
        observation=BASELINE_NOT_PROVEN
    fi
    [ "$(cat "$d/journal")" = "$before" ] || exit 4
    [ ! -e "$d/.journal-lock" ] && [ ! -L "$d/.journal-lock" ] || exit 4
    [ ! -e "$d/.journal-next" ] && [ ! -L "$d/.journal-next" ] || exit 4
    printf 'observation=%s\n' "$observation"
    # Even a matching baseline cannot clear an uncertain journal, prove a
    # consistent native database, or establish physical client connectivity.
    exit 3
)

case "$op" in
    check)
        [ "$#" -eq 0 ] || exit 2
        verify_transfer
        target_passive_uci
        [ ! -e "$d" ] && [ ! -L "$d" ] || exit 1
        printf '%s  %s\n' '9cae5d8dcc9e06f5330732c78a73f077363386c8852fcd8a4db70919705561ec' /sbin/usteerd | sha256sum -c
        /etc/init.d/usteer enabled
        pidof usteerd >/dev/null
        ubus -t 3 call usteer get_config >/dev/null
        apk --keys-dir /mnt/lab/trust --no-network verify "/mnt/lab/$old_name"
        apk --keys-dir /mnt/lab/trust --no-network verify "/mnt/lab/$new_name"
        echo 'PASS LAB_CHECKED (not production target CHECKED)';;
    status)
        [ "$#" -eq 0 ] || exit 2
        if [ ! -e "$d" ] && [ ! -L "$d" ]; then echo 'state=NO_ACTIVE_TRANSACTION'; exit 0; fi
        current=$(state) || { echo 'state=INCOMPLETE_OR_INVALID'; exit 1; }
        printf 'state=%s\n' "$current"
        echo 'scope=DISPOSABLE_GUEST_ONLY'
        echo 'installation_authorized=false';;
    stage)
        [ "$#" -eq 0 ] || exit 2
        sh /mnt/lab/target-interface.sh check
        sh /mnt/lab/guest.sh stage_confirm
        verify_copied_transfer
        [ "$(state)" = STAGED ]
        echo 'PASS LAB_STAGE_BOUND_TO_HOST_VERIFICATION';;
    apply)
        require_approval --approve-lab-apply "$@"
        [ "$(state)" = STAGED ]
        target_passive_uci
        verify_copied_transfer
        sh /mnt/lab/guest.sh arm
        sh /mnt/lab/guest.sh apply
        [ "$(state)" = CANDIDATE_READY ]
        echo 'PASS LAB_APPLY_AWAITING_EXPLICIT_CONFIRMATION';;
    confirm)
        require_approval --approve-lab-confirm "$@"
        [ "$(state)" = CANDIDATE_READY ]
        verify_copied_transfer
        sh /mnt/lab/guest.sh confirm
        [ "$(state)" = CONFIRMED ]
        echo 'PASS LAB_EXPLICIT_CONFIRMATION';;
    recover)
        if [ "$#" -eq 1 ] && [ "$1" = --inspect-lab-recovery ]; then
            inspect_recovery
            exit 3
        fi
        # Observe accepted watchdog recovery after reboot, never retry an
        # uncertain native APK operation or pretend to provide local rescue.
        require_approval --verify-lab-recovery "$@"
        current=$(state)
        case "$current" in
            CANDIDATE_READY|RECOVERING|RECOVERY_INFLIGHT|RECOVERY_APK_DONE|RECOVERED) ;;
            *) echo 'local recovery required or invalid state; no mutation'; exit 3;;
        esac
        sh /mnt/lab/guest.sh wait_recovery
        echo 'PASS LAB_RECOVERY_VERIFIED';;
    *) exit 2;;
esac
