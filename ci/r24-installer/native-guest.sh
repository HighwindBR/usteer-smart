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
    stage|stage_confirm|stage_claimed|stage_apk_done|stage_uncertain)
        (cd /mnt/lab; sha256sum -c signed-inputs.sha256)
        old=$(sha256sum "/mnt/lab/$old_name" | awk '{print $1}')
        new=$(sha256sum "/mnt/lab/$new_name" | awk '{print $1}')
        key=$(sha256sum /mnt/lab/trust/lab-public.pem | awk '{print $1}')
        # Negative first: incorrect independently supplied digest.
        if [ "$phase" = stage ]; then
            if target_stage "$S/rejected" /mnt/lab "$(printf '%064d' 0)" "$new" "$key"; then exit 1; fi
            [ ! -e "$S/rejected/journal" ]
            echo 'PASS wrong digest cannot stage'
            printf '%s\n' 'synthetic preexisting sidecar - laboratory only' >/etc/config/usteer.apk-new
        fi
        # Exercise both optional sidecar variants over the two resume cases.
        if [ "$phase" = stage_claimed ]; then
            printf '%s\n' 'synthetic preexisting sidecar - checkpoint lab' >/etc/config/usteer.apk-new
        elif [ "$phase" = stage_apk_done ]; then
            rm -f /etc/config/usteer.apk-new
        fi
        target_stage "$S/active" /mnt/lab "$old" "$new" "$key"
        grep -q '^STAGED ' "$S/active/journal"
        case "$phase" in
            stage_claimed) echo RECOVERING >"$S/active/test.pause";;
            stage_apk_done) echo RECOVERY_APK_DONE >"$S/active/test.pause";;
        esac
        if target_stage "$S/active" /mnt/lab "$old" "$new" "$key"; then exit 1; fi
        target_verify_baseline "$S/active"
        echo 'PASS native signed target staging and unchanged baseline';;
    arm)
        d="$S/active"
        target_verify_baseline "$d"
        cp /mnt/lab/transaction.sh /mnt/lab/target-stage.sh /mnt/lab/native-worker.sh "$S/"
        cp /mnt/lab/APK_GUEST_LAB_ONLY "$S/"
        cp /mnt/lab/native-init.sh /etc/init.d/r24-installer-lab
        chmod 755 /etc/init.d/r24-installer-lab
        /etc/init.d/r24-installer-lab enable
        /etc/init.d/r24-installer-lab start
        i=0
        until [ -s "$d/watchdog.pid" ]; do i=$((i+1)); [ "$i" -lt 30 ]; sleep 1; done
        kill -0 "$(cat "$d/watchdog.pid")"
        journal_transition "$d" arm 600
        echo 'PASS independent procd watchdog running before upgrade';;
    apply)
        d="$S/active"
        target_verify_baseline "$d"
        kill -0 "$(cat "$d/watchdog.pid")"
        target_apk "$d" add --simulate "$d/candidate.apk"
        journal_transition "$d" begin_upgrade
        target_apk "$d" add "$d/candidate.apk"
        target_verify_candidate "$d"
        journal_transition "$d" upgrade_done
        echo 'PASS native upgrade and candidate readiness';;
    wait_claimed|wait_apk_done)
        d="$S/active"
        case "$phase" in
            wait_claimed) expected=RECOVERING;;
            *) expected=RECOVERY_APK_DONE;;
        esac
        i=0
        until [ -f "$d/test.paused" ]; do
            i=$((i+1)); [ "$i" -lt 150 ] || { cat "$d/watchdog.log"; exit 1; }
            sleep 2
            [ ! -f "$d/watchdog.failed" ] || { cat "$d/watchdog.log"; exit 1; }
        done
        [ "$(cat "$d/test.paused")" = "$expected" ]
        grep -q "^$expected " "$d/journal"
        echo "PASS durable checkpoint $expected"
        cat "$d/watchdog.log";;
    resume_claimed|resume_apk_done)
        d="$S/active"
        case "$phase" in
            resume_claimed) expected=RECOVERING;;
            *) expected=RECOVERY_APK_DONE;;
        esac
        i=0
        until grep -q '^RECOVERED ' "$d/journal"; do
            i=$((i+1)); [ "$i" -lt 150 ] || { cat "$d/watchdog.log"; exit 1; }
            sleep 2
            [ ! -f "$d/watchdog.failed" ] || { cat "$d/watchdog.log"; exit 1; }
        done
        cat "$d/watchdog.log"
        grep -Fx "WATCHDOG_RESUME $expected" "$d/watchdog.log"
        [ "$(grep -c '^WATCHDOG_APK_APPLY_BEGIN
        i=0
        until grep -q '^RECOVERED ' "$d/journal"; do
            i=$((i+1)); [ "$i" -lt 150 ] || { cat "$d/watchdog.log"; exit 1; }
            sleep 2
            [ ! -f "$d/watchdog.failed" ] || { cat "$d/watchdog.log"; exit 1; }
        done
        cat "$d/watchdog.log"
        grep -Fx 'WATCHDOG_REASON REBOOT' "$d/watchdog.log"
        target_verify_baseline "$d"
        echo 'PASS independent watchdog restored exact baseline'
        /etc/init.d/r24-installer-lab stop
        /etc/init.d/r24-installer-lab disable
        mv "$d" "$S/reboot-complete"
        echo 'PASS reboot recovery before deadline';;
    confirm)
        d="$S/active"
        target_verify_candidate "$d"
        journal_transition "$d" confirm
        grep -q '^CONFIRMED ' "$d/journal"
        # Watchdog must exit without performing rollback.
        i=0
        while kill -0 "$(cat "$d/watchdog.pid")" 2>/dev/null; do
            i=$((i+1)); [ "$i" -lt 30 ]; sleep 1
        done
        [ ! -f "$d/watchdog.failed" ]
        cp -p /etc/apk/world "$d/confirmed.world"
        cp "$d/current.effective" "$d/confirmed.effective"
        sync
        echo 'PASS explicit confirmation and watchdog exit';;
    confirmed_boot)
        d="$S/active"
        grep -q '^CONFIRMED ' "$d/journal"
        target_verify_candidate "$d"
        cmp "$d/confirmed.world" /etc/apk/world
        cmp "$d/confirmed.effective" "$d/current.effective"
        [ ! -f "$d/watchdog.failed" ]
        echo 'PASS confirmed candidate survives reboot without rollback'
        /etc/init.d/r24-installer-lab stop
        /etc/init.d/r24-installer-lab disable;;
    *) exit 2;;
esac
 "$d/watchdog.log")" -eq 1 ]
        [ "$(grep -c '^WATCHDOG_APK_APPLY_END
        i=0
        until grep -q '^RECOVERED ' "$d/journal"; do
            i=$((i+1)); [ "$i" -lt 150 ] || { cat "$d/watchdog.log"; exit 1; }
            sleep 2
            [ ! -f "$d/watchdog.failed" ] || { cat "$d/watchdog.log"; exit 1; }
        done
        cat "$d/watchdog.log"
        grep -Fx 'WATCHDOG_REASON REBOOT' "$d/watchdog.log"
        target_verify_baseline "$d"
        echo 'PASS independent watchdog restored exact baseline'
        /etc/init.d/r24-installer-lab stop
        /etc/init.d/r24-installer-lab disable
        mv "$d" "$S/reboot-complete"
        echo 'PASS reboot recovery before deadline';;
    confirm)
        d="$S/active"
        target_verify_candidate "$d"
        journal_transition "$d" confirm
        grep -q '^CONFIRMED ' "$d/journal"
        # Watchdog must exit without performing rollback.
        i=0
        while kill -0 "$(cat "$d/watchdog.pid")" 2>/dev/null; do
            i=$((i+1)); [ "$i" -lt 30 ]; sleep 1
        done
        [ ! -f "$d/watchdog.failed" ]
        cp -p /etc/apk/world "$d/confirmed.world"
        cp "$d/current.effective" "$d/confirmed.effective"
        sync
        echo 'PASS explicit confirmation and watchdog exit';;
    confirmed_boot)
        d="$S/active"
        grep -q '^CONFIRMED ' "$d/journal"
        target_verify_candidate "$d"
        cmp "$d/confirmed.world" /etc/apk/world
        cmp "$d/confirmed.effective" "$d/current.effective"
        [ ! -f "$d/watchdog.failed" ]
        echo 'PASS confirmed candidate survives reboot without rollback'
        /etc/init.d/r24-installer-lab stop
        /etc/init.d/r24-installer-lab disable;;
    *) exit 2;;
esac
 "$d/watchdog.log")" -eq 1 ]
        if [ "$phase" = resume_apk_done ]; then
            grep -Fx WATCHDOG_SKIP_COMPLETED_APK "$d/watchdog.log"
        fi
        target_verify_baseline "$d"
        /etc/init.d/r24-installer-lab stop
        /etc/init.d/r24-installer-lab disable
        mv "$d" "$S/$phase-complete"
        echo "PASS resumed $expected with one native rollback";;
    mark_uncertain)
        d="$S/active"
        target_verify_baseline "$d"
        # Synthetic in-flight checkpoint only, no actual partial APK write.
        journal_transition "$d" begin_upgrade
        sync
        echo 'PASS synthetic UPGRADE_INFLIGHT checkpoint';;
    uncertain_boot)
        d="$S/active"
        i=0
        until grep -q '^NEEDS_LOCAL_RECOVERY ' "$d/journal"; do
            i=$((i+1)); [ "$i" -lt 60 ]; sleep 1
        done
        target_verify_baseline "$d"
        if grep -q '^WATCHDOG_APK_APPLY_BEGIN
        i=0
        until grep -q '^RECOVERED ' "$d/journal"; do
            i=$((i+1)); [ "$i" -lt 150 ] || { cat "$d/watchdog.log"; exit 1; }
            sleep 2
            [ ! -f "$d/watchdog.failed" ] || { cat "$d/watchdog.log"; exit 1; }
        done
        cat "$d/watchdog.log"
        grep -Fx 'WATCHDOG_REASON REBOOT' "$d/watchdog.log"
        target_verify_baseline "$d"
        echo 'PASS independent watchdog restored exact baseline'
        /etc/init.d/r24-installer-lab stop
        /etc/init.d/r24-installer-lab disable
        mv "$d" "$S/reboot-complete"
        echo 'PASS reboot recovery before deadline';;
    confirm)
        d="$S/active"
        target_verify_candidate "$d"
        journal_transition "$d" confirm
        grep -q '^CONFIRMED ' "$d/journal"
        # Watchdog must exit without performing rollback.
        i=0
        while kill -0 "$(cat "$d/watchdog.pid")" 2>/dev/null; do
            i=$((i+1)); [ "$i" -lt 30 ]; sleep 1
        done
        [ ! -f "$d/watchdog.failed" ]
        cp -p /etc/apk/world "$d/confirmed.world"
        cp "$d/current.effective" "$d/confirmed.effective"
        sync
        echo 'PASS explicit confirmation and watchdog exit';;
    confirmed_boot)
        d="$S/active"
        grep -q '^CONFIRMED ' "$d/journal"
        target_verify_candidate "$d"
        cmp "$d/confirmed.world" /etc/apk/world
        cmp "$d/confirmed.effective" "$d/current.effective"
        [ ! -f "$d/watchdog.failed" ]
        echo 'PASS confirmed candidate survives reboot without rollback'
        /etc/init.d/r24-installer-lab stop
        /etc/init.d/r24-installer-lab disable;;
    *) exit 2;;
esac
 "$d/watchdog.log"; then exit 1; fi
        if journal_transition "$d" begin_upgrade; then exit 1; fi
        if journal_transition "$d" begin_recovery; then exit 1; fi
        cat "$d/watchdog.log"
        /etc/init.d/r24-installer-lab stop
        /etc/init.d/r24-installer-lab disable
        mv "$d" "$S/uncertain-complete"
        echo 'PASS uncertain reboot refuses automatic native APK mutation';;
    wait_recovery)
        d="$S/active"
        i=0
        until grep -q '^RECOVERED ' "$d/journal"; do
            i=$((i+1)); [ "$i" -lt 150 ] || { cat "$d/watchdog.log"; exit 1; }
            sleep 2
            [ ! -f "$d/watchdog.failed" ] || { cat "$d/watchdog.log"; exit 1; }
        done
        cat "$d/watchdog.log"
        grep -Fx 'WATCHDOG_REASON REBOOT' "$d/watchdog.log"
        target_verify_baseline "$d"
        echo 'PASS independent watchdog restored exact baseline'
        /etc/init.d/r24-installer-lab stop
        /etc/init.d/r24-installer-lab disable
        mv "$d" "$S/reboot-complete"
        echo 'PASS reboot recovery before deadline';;
    confirm)
        d="$S/active"
        target_verify_candidate "$d"
        journal_transition "$d" confirm
        grep -q '^CONFIRMED ' "$d/journal"
        # Watchdog must exit without performing rollback.
        i=0
        while kill -0 "$(cat "$d/watchdog.pid")" 2>/dev/null; do
            i=$((i+1)); [ "$i" -lt 30 ]; sleep 1
        done
        [ ! -f "$d/watchdog.failed" ]
        cp -p /etc/apk/world "$d/confirmed.world"
        cp "$d/current.effective" "$d/confirmed.effective"
        sync
        echo 'PASS explicit confirmation and watchdog exit';;
    confirmed_boot)
        d="$S/active"
        grep -q '^CONFIRMED ' "$d/journal"
        target_verify_candidate "$d"
        cmp "$d/confirmed.world" /etc/apk/world
        cmp "$d/confirmed.effective" "$d/current.effective"
        [ ! -f "$d/watchdog.failed" ]
        echo 'PASS confirmed candidate survives reboot without rollback'
        /etc/init.d/r24-installer-lab stop
        /etc/init.d/r24-installer-lab disable;;
    *) exit 2;;
esac
