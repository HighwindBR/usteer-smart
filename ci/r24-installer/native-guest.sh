#!/bin/sh
# Disposable QEMU guest only. Do not use on physical devices.
set -eu
[ "$(uname -m)" = aarch64 ]
tr '\000' ' ' </proc/device-tree/model | grep -qi virt
grep -E '^/dev/vda /mnt/lab ext4 ro[, ]' /proc/mounts >/dev/null
[ -f /mnt/lab/APK_GUEST_LAB_ONLY ]
. /mnt/lab/transaction.sh
. /mnt/lab/target-stage.sh
S=/root/r24-native-installer-lab
umask 077
mkdir -p "$S"
chmod 700 "$S"
phase=$1
case "$phase" in
    seed|configure|baseline)
        exec sh /mnt/lab/guest-original.sh "$phase";;
    stage)
        (cd /mnt/lab; sha256sum -c signed-inputs.sha256)
        old=$(sha256sum "/mnt/lab/$old_name" | awk '{print $1}')
        new=$(sha256sum "/mnt/lab/$new_name" | awk '{print $1}')
        key=$(sha256sum /mnt/lab/trust/lab-public.pem | awk '{print $1}')
        # Negative first: incorrect independently supplied digest.
        if target_stage "$S/rejected" /mnt/lab "$(printf '%064d' 0)" "$new" "$key"; then exit 1; fi
        [ ! -e "$S/rejected/journal" ]
        echo 'PASS wrong digest cannot stage'
        target_stage "$S/active" /mnt/lab "$old" "$new" "$key"
        grep -q '^STAGED ' "$S/active/journal"
        if target_stage "$S/active" /mnt/lab "$old" "$new" "$key"; then exit 1; fi
        target_verify_baseline "$S/active"
        echo 'PASS native signed target staging and unchanged baseline';;
    arm)
        d="$S/active"
        target_verify_baseline "$d"
        cp /mnt/lab/transaction.sh /mnt/lab/target-stage.sh /mnt/lab/native-worker.sh "$S/"
        cp /mnt/lab/native-init.sh /etc/init.d/r24-installer-lab
        chmod 755 /etc/init.d/r24-installer-lab
        /etc/init.d/r24-installer-lab enable
        /etc/init.d/r24-installer-lab start
        i=0
        until [ -s "$d/watchdog.pid" ]; do i=$((i+1)); [ "$i" -lt 30 ]; sleep 1; done
        kill -0 "$(cat "$d/watchdog.pid")"
        journal_transition "$d" arm 90
        echo 'PASS independent procd watchdog running before upgrade';;
    apply)
        d="$S/active"
        target_verify_baseline "$d"
        kill -0 "$(cat "$d/watchdog.pid")"
        target_apk "$d" add --simulate "$d/candidate.apk"
        journal_transition "$d" begin_upgrade
        target_apk "$d" add "$d/candidate.apk"
        target_packages "$d/current.packages"
        grep -Fxq usteer-ng-0.2.0-r24 "$d/current.packages"
        sed '/^usteer-ng-/d' "$d/baseline.packages" >"$d/base.other"
        sed '/^usteer-ng-/d' "$d/current.packages" >"$d/current.other"
        cmp "$d/base.other" "$d/current.other"
        if cmp -s "$d/baseline.elf" /sbin/usteerd; then exit 1; fi
        cmp "$d/baseline.config" /etc/config/usteer
        target_health "$d/current.effective"
        jsonfilter -i "$d/current.effective" -e '@.local_mode' | grep -Ex 'true|1'
        target_protected >"$d/current.protected"
        cmp "$d/baseline.protected" "$d/current.protected"
        journal_transition "$d" upgrade_done
        echo 'PASS native upgrade and candidate readiness';;
    wait_recovery)
        d="$S/active"
        i=0
        until grep -q '^RECOVERED ' "$d/journal"; do
            i=$((i+1)); [ "$i" -lt 150 ] || { cat "$d/watchdog.log"; exit 1; }
            sleep 2
            [ ! -f "$d/watchdog.failed" ] || { cat "$d/watchdog.log"; exit 1; }
        done
        cat "$d/watchdog.log"
        target_verify_baseline "$d"
        echo 'PASS independent watchdog restored exact baseline'
        /etc/init.d/r24-installer-lab stop
        /etc/init.d/r24-installer-lab disable
        mv "$d" "$S/timeout-complete";;
    *) exit 2;;
esac
