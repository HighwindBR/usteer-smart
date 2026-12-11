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
    seed|baseline)
        exec sh /mnt/lab/guest-original.sh "$phase";;
    configure)
        # Synthetic setup BEFORE the baseline snapshot. Never a production
        # profile migration and never a change performed by target apply.
        uci set 'usteer.@usteer[0].local_mode=1'
        uci set 'usteer.@usteer[0].suppress_btm_query_replies=1'
        for k in aggressiveness assoc_steering probe_steering load_kick_enabled target_measurement_enabled min_snr min_connect_snr initial_connect_delay band_steering_interval roam_scan_snr roam_trigger_snr link_measurement_interval load_balancing_threshold; do
            uci set "usteer.@usteer[0].$k=0"
        done
        uci -q delete 'usteer.@usteer[0].aggressiveness_mac_list' || :
        uci -q delete 'usteer.@usteer[0].node_up_script' || :
        uci commit usteer
        target_passive_uci
        exec sh /mnt/lab/guest-original.sh "$phase";;
    reject_profile_confirm)
        d="$S/active"
        before=$(cat "$d/journal")
        case "$before" in 'CANDIDATE_READY '*) ;; *) exit 1;; esac
        target_verify_candidate "$d"
        # Runtime-only divergence; no RF and no persistent UCI change.
        ubus call usteer set_config '{"suppress_btm_query_replies":false}'
        ubus call usteer get_config >"$d/profile-negative.json"
        target_passive_scalar "$d/profile-negative.json" suppress_btm_query_replies 'false|0'
        rc=0
        sh /mnt/lab/target-interface.sh confirm --approve-lab-confirm || rc=$?
        [ "$rc" -ne 0 ] || exit 1
        [ "$(cat "$d/journal")" = "$before" ] || exit 1
        cmp "$d/baseline.config" /etc/config/usteer
        /etc/init.d/usteer reload
        target_verify_candidate "$d"
        [ "$(cat "$d/journal")" = "$before" ] || exit 1
        echo 'PASS LAB_NONPASSIVE_EFFECTIVE_CONFIRM_REFUSED';;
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
        [ "$(grep -c '^WATCHDOG_APK_APPLY_BEGIN$' "$d/watchdog.log")" -eq 1 ]
        [ "$(grep -c '^WATCHDOG_APK_APPLY_END$' "$d/watchdog.log")" -eq 1 ]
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
    inspect_uncertain)
        d="$S/active"
        i=0
        until grep -q '^NEEDS_LOCAL_RECOVERY ' "$d/journal" && [ -s "$d/watchdog.failed" ] && ! kill -0 "$(cat "$d/watchdog.pid")" 2>/dev/null; do
            i=$((i+1)); [ "$i" -lt 60 ] || exit 1; sleep 1
        done
        # Snapshot all existing transaction files, package state and live
        # baseline before invoking read-only inspection.
        snapshot_inspection() (
            set -eu
            find "$d" -type f | sort | xargs sha256sum
            sha256sum /etc/apk/world /etc/config/usteer /sbin/usteerd /etc/init.d/usteer
            target_protected
            apk --no-network info -v | sort
            pidof usteerd
        )
        snapshot_inspection >"$S/inspect.before"
        rc=0
        sh /mnt/lab/target-interface.sh recover --inspect-lab-recovery >"$S/inspect.out" || rc=$?
        [ "$rc" -eq 3 ] || exit 1
        cat "$S/inspect.out"
        grep -Fx 'observation=BASELINE_MATCH_LAB' "$S/inspect.out"
        grep -Fx 'automatic_mutation=false' "$S/inspect.out"
        snapshot_inspection >"$S/inspect.after"
        cmp "$S/inspect.before" "$S/inspect.after"
        echo 'PASS LAB_UNCERTAIN_INSPECTION_BASELINE_NO_MUTATION'
        # Synthetic corruption of a backup, not an interrupted APK.
        cp -p "$d/baseline.config" "$S/inspection-fixture-original"
        printf '\n# corrupted laboratory backup fixture\n' >>"$d/baseline.config"
        snapshot_inspection >"$S/inspect.before"
        rc=0
        sh /mnt/lab/target-interface.sh recover --inspect-lab-recovery >"$S/inspect.out" || rc=$?
        [ "$rc" -eq 4 ] || exit 1
        grep -Fx 'observation=UNVERIFIED_INPUTS' "$S/inspect.out"
        snapshot_inspection >"$S/inspect.after"
        cmp "$S/inspect.before" "$S/inspect.after"
        cp -p "$S/inspection-fixture-original" "$d/baseline.config"
        echo 'PASS LAB_UNCERTAIN_INSPECTION_BAD_BACKUP_REFUSED'
        rc=0
        sh /mnt/lab/target-interface.sh recover --verify-lab-recovery || rc=$?
        [ "$rc" -eq 3 ] || exit 1
        grep -q '^NEEDS_LOCAL_RECOVERY ' "$d/journal"
        echo 'PASS LAB_UNCERTAIN_REPLAY_REFUSED';;
    uncertain_boot)
        d="$S/active"
        i=0
        until grep -q '^NEEDS_LOCAL_RECOVERY ' "$d/journal"; do
            i=$((i+1)); [ "$i" -lt 60 ]; sleep 1
        done
        target_verify_baseline "$d"
        if grep -q '^WATCHDOG_APK_APPLY_BEGIN$' "$d/watchdog.log"; then exit 1; fi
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
