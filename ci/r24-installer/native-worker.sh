#!/bin/sh
# Lab-only procd worker. No network. Only completed candidate transactions
# are eligible for autonomous restoration in this bounded integration.
set -eu
[ "$(uname -m)" = aarch64 ]
tr '\000' ' ' </proc/device-tree/model | grep -qi virt
[ -f /mnt/lab/APK_GUEST_LAB_ONLY ]
S=/root/r24-native-installer-lab
d="$S/active"
. "$S/transaction.sh"
. "$S/target-stage.sh"
umask 077
exec >>"$d/watchdog.log" 2>&1
trap 'rc=$?; if [ "$rc" -ne 0 ]; then echo "$rc" >"$d/watchdog.failed"; sync; fi' 0
echo $$ >"$d/watchdog.pid"
sync
while :; do
    IFS=' ' read -r state boot deadline <"$d/journal"
    case "$state" in
        STAGED|PENDING|UPGRADE_INFLIGHT) sleep 1;;
        CANDIDATE_READY)
            if [ "$(journal_boot)" = "$boot" ] && [ "$(journal_now)" -lt "$deadline" ]; then
                sleep 1
                continue
            fi
            journal_transition "$d" reconcile || exit 1
            break;;
        CONFIRMED|RECOVERED) exit 0;;
        *) exit 1;;
    esac
done
target_verify_stage "$d"
target_apk "$d" add --simulate "$d/rollback.apk"
journal_transition "$d" begin_recovery
cp -p "$d/baseline.config" /etc/config/usteer
target_apk "$d" add "$d/rollback.apk"
journal_transition "$d" recovery_apk_done
case "$(cat "$d/sidecar.state")" in
    present) cp -p "$d/baseline.sidecar" /etc/config/usteer.apk-new;;
    absent) rm -f /etc/config/usteer.apk-new;;
    *) exit 1;;
esac
sort "$d/baseline.world" >"$d/original.world.sorted"
sort /etc/apk/world >"$d/current.world.sorted"
cmp "$d/original.world.sorted" "$d/current.world.sorted"
cp -p "$d/baseline.world" /etc/apk/world
target_verify_baseline "$d"
journal_transition "$d" recovered
echo 'PASS WATCHDOG_NATIVE_RECOVERY'
