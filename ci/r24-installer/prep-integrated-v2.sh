#!/bin/sh
# Disposable QEMU integration only; never a production CLI.
set -eu
umask 077
export LC_ALL=C
[ "$(uname -m)" = aarch64 ]
tr '\000' ' ' </proc/device-tree/model | grep -qi virt
grep -E '^/dev/vda /mnt/lab ext4 ro[, ]' /proc/mounts >/dev/null
[ -f /mnt/lab/APK_GUEST_LAB_ONLY ]
[ -f /mnt/lab/R24_PREP_INTEGRATION_ONLY ]
[ "$#" -eq 1 ]
. /mnt/lab/transaction.sh
. /mnt/lab/target-stage.sh
. /mnt/lab/production_clock.sh
S=/root/r24-prep-integration
D=$S/active
C=/etc/config/usteer
P=$C.apk-new
mkdir -p "$S"
chmod 700 "$S"
# No unlink/recreate of the lock inode, even between transactions.
exec 9>>"$S/lock"
regular() {
    [ -f "$1" ] && [ ! -L "$1" ] || return 1
    ls -ldn "$1" | awk 'NR==1 && $1 ~ /^-/ && $2==1 {ok=1} END{exit !ok}'
}
optional() { if [ -e "$1" ] || [ -L "$1" ]; then regular "$1"; fi; }
meta() { ls -ldn "$1" | awk 'NR==1 {print $1,$3,$4}'; }
profile() {
    case "$1" in original) ag=1; bi=120000; li=60000;; candidate) ag=0; bi=0; li=0;; *) return 1;; esac
    cat <<PROFILE
config usteer
    option local_mode '1'
    option assoc_steering '0'
    option probe_steering '0'
    option load_kick_enabled '0'
    option min_snr '0'
    option min_connect_snr '0'
    option initial_connect_delay '0'
    option roam_scan_snr '0'
    option roam_trigger_snr '0'
    option aggressiveness '$ag'
    option band_steering_interval '$bi'
    option link_measurement_interval '$li'
    option debug_level '2'
    option lab_label 'preserve me'
    list lab_list 'first'
    list lab_list 'second'
PROFILE
    if [ "$1" = candidate ]; then
        printf "    option suppress_btm_query_replies '1'\n    option target_measurement_enabled '0'\n    option load_balancing_threshold '0'\n"
    fi
}
no_delta() { x=$(uci changes usteer) || return 1; [ -z "$x" ]; }
export_live() { no_delta || return 1; uci export usteer; }
# Native fsync, not a power-loss claim. A stale intent or next file refuses writes.
write_state() {
    [ ! -e "$D/progress.next" ] && [ ! -L "$D/progress.next" ] || return 1
    [ ! -e "$D/progress.intent" ] && [ ! -L "$D/progress.intent" ] || return 1
    : >"$D/progress.intent" || return 1
    fsync "$D/progress.intent" && fsync "$D" || return 1
    printf '%s %s %s %s\n' "$1" "$saved_boot" "$deadline" "$binding" >"$D/progress.next" || return 1
    fsync "$D/progress.next" || return 1
    mv "$D/progress.next" "$D/progress" || return 1
    fsync "$D" || return 1
    rm "$D/progress.intent" || return 1
    fsync "$D" || return 1
}
read_state() {
    regular "$D/progress" || return 1
    [ "$(wc -l <"$D/progress")" -eq 1 ] || return 1
    [ ! -e "$D/progress.next" ] && [ ! -L "$D/progress.next" ] || return 1
    [ ! -e "$D/progress.intent" ] && [ ! -L "$D/progress.intent" ] || return 1
    regular "$D/anchor" || return 1
    IFS=' ' read -r state saved_boot deadline binding extra <"$D/progress" || return 1
    [ -z "$extra" ] && [ "$(cat "$D/progress")" = "$state $saved_boot $deadline $binding" ] || return 1
    case "$state" in ORIGINAL_STAGED|ARMED|MIGRATION_INFLIGHT|PROFILE_READY|UPGRADE_INFLIGHT|CANDIDATE_READY|CONFIRMED|RECOVERING|RECOVERY_INFLIGHT|RECOVERY_APK_DONE|RECOVERED|NEEDS_LOCAL_RECOVERY) ;; *) return 1;; esac
    case "$deadline" in ''|*[!0-9]*) return 1;; esac
    [ "$(printf '%s\n' "$deadline" | awk '{printf "%.0f",$0+0}')" = "$deadline" ] && [ "$deadline" -le 99999999999 ] || return 1
    printf '%s\n' "$saved_boot" | grep -Eq '^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$' || return 1
    [ "$(sha256sum "$D/anchor" | awk '{print $1}')" = "$binding" ] || return 1
}
verify_stage() {
    for f in anchor backup.sha256 inputs.sha256 baseline.config baseline.world baseline.init baseline.elf baseline.packages baseline.effective baseline.protected sidecar.state candidate-elf.sha256 original.export expected.export original.meta candidate.apk rollback.apk keys/lab-public.pem; do regular "$D/$f" || return 1; done
    if [ "$(cat "$D/sidecar.state")" = present ]; then regular "$D/baseline.sidecar" && regular "$D/sidecar.meta" || return 1; fi
    [ "$(sha256sum "$D/anchor" | awk '{print $1}')" = "$binding" ] || return 1
    (cd "$D" && sha256sum -c anchor) >/dev/null || return 1
    target_verify_stage "$D" >/dev/null
}
fresh() {
    now=$(clock_cs) || return 2
    boot=$(boot_id) || return 2
    [ "$boot" = "$saved_boot" ] && [ "$now" -lt "$deadline" ]
}
# Only the single expected package action; no fallback/force repair.
plan() {
    target_apk "$D" add --simulate "$D/$1.apk" >"$D/$1.plan" 2>&1 || return 1
    grep -E '^\([0-9]+/[0-9]+\)' "$D/$1.plan" >"$D/plan.actions" || return 1
    [ "$(cat "$D/plan.actions")" = "$2" ]
}
world_other() { awk '!/^usteer-ng><Q1[A-Za-z0-9+\/=]+$/ {print}' "$1" | sort; }
world_pin() { grep -E '^usteer-ng><Q1[A-Za-z0-9+/=]+$' "$1"; }
verify_candidate() {
    verify_stage || return 1
    regular "$C" && optional "$P" && regular /etc/apk/world || return 1
    export_live >"$D/live.export" && cmp "$D/expected.export" "$D/live.export" || return 1
    target_passive_uci || return 1
    printf '%s  %s\n' "$(cat "$D/candidate-elf.sha256")" /sbin/usteerd | sha256sum -c || return 1
    target_packages "$D/current.packages" || return 1
    sed 's/^usteer-ng-0\.0\.1-r1$/usteer-ng-0.2.0-r24/' "$D/baseline.packages" | sort >"$D/wanted.packages"
    cmp "$D/wanted.packages" "$D/current.packages" || return 1
    target_protected >"$D/current.protected" && cmp "$D/baseline.protected" "$D/current.protected" || return 1
    world_other "$D/baseline.world" >"$D/world.before.other"
    world_other /etc/apk/world >"$D/world.after.other"
    cmp "$D/world.before.other" "$D/world.after.other" || return 1
    a=$(world_pin "$D/baseline.world") && b=$(world_pin /etc/apk/world) || return 1
    [ "$(printf '%s\n' "$a" | wc -l)" -eq 1 ] && [ "$(printf '%s\n' "$b" | wc -l)" -eq 1 ] && [ "$a" != "$b" ] || return 1
    target_health "$D/current.effective" && target_passive_effective "$D/current.effective"
}
restore_file() {
    regular "$1" && optional "$2" || return 1
    t=$(mktemp "$2.r24.XXXXXX") || return 1
    cp -p "$1" "$t" && fsync "$t" && mv "$t" "$2" && fsync "$(dirname "$2")"
}
verify_old_core() {
    verify_stage || return 1
    cmp "$D/baseline.elf" /sbin/usteerd && cmp "$D/baseline.init" /etc/init.d/usteer && cmp "$D/baseline.config" "$C" || return 1
    target_packages "$D/current.packages" && cmp "$D/baseline.packages" "$D/current.packages" || return 1
    target_protected >"$D/current.protected" && cmp "$D/baseline.protected" "$D/current.protected" || return 1
    sort "$D/baseline.world" >"$D/world.before.sorted" && sort /etc/apk/world >"$D/world.after.sorted" && cmp "$D/world.before.sorted" "$D/world.after.sorted"
}
restore_known() {
    # Recovery claim is durable; verify complete candidate before first mutation.
    verify_candidate || { write_state NEEDS_LOCAL_RECOVERY; return 1; }
    plan rollback '(1/1) Downgrading usteer-ng (0.2.0-r24 -> 0.0.1-r1)' || { write_state NEEDS_LOCAL_RECOVERY; return 1; }
    write_state RECOVERY_INFLIGHT || return 1
    restore_file "$D/baseline.config" "$C" || return 1
    echo 'R24_NATIVE_ROLLBACK_BEGIN'
    target_apk "$D" -vv add "$D/rollback.apk" || return 1
    echo 'R24_NATIVE_ROLLBACK_END'
    verify_old_core || return 1
    write_state RECOVERY_APK_DONE || return 1
    if [ -f "$D/test.stop-after-apk" ]; then
        rm "$D/test.stop-after-apk" && fsync "$D" || return 1
        echo 'LAB_STOP_AFTER_NATIVE_APK_CHECKPOINT'
        kill -KILL "$$"
        return 1
    fi
    finish_restore
}
finish_restore() {
    verify_old_core || { write_state NEEDS_LOCAL_RECOVERY; return 1; }
    restore_file "$D/baseline.config" "$C" || return 1
    restore_file "$D/baseline.world" /etc/apk/world || return 1
    case "$(cat "$D/sidecar.state")" in
        present) restore_file "$D/baseline.sidecar" "$P" || return 1; [ "$(meta "$P")" = "$(cat "$D/sidecar.meta")" ] || return 1;;
        absent) optional "$P" && rm -f "$P" && fsync /etc/config || return 1;;
        *) return 1;;
    esac
    [ "$(meta "$C")" = "$(cat "$D/original.meta")" ] || return 1
    target_verify_baseline "$D" || return 1
    write_state RECOVERED || return 1
    echo 'PASS INTEGRATED_NATIVE_ORIGINAL_RECOVERED'
}
ready() {
    # Acknowledgement is bound to the staged transaction, boot, and procd PID.
    regular "$D/ready" || return 1
    IFS=' ' read -r rb rp rt extra <"$D/ready" || return 1
    [ -z "$extra" ] && [ "$rb" = "$(boot_id)" ] && [ "$rt" = "$binding" ] || return 1
    case "$rp" in ''|0|*[!0-9]*) return 1;; esac
    actual=$(ubus -t 3 call service list '{"name":"r24-prep-lab"}' | jsonfilter -e '@["r24-prep-lab"].instances.watchdog.pid') || return 1
    [ "$actual" = "$rp" ] && kill -0 "$rp"
}
worker_tick() {
    read_state || return 1
    case "$state" in
        ORIGINAL_STAGED|CONFIRMED|RECOVERED|NEEDS_LOCAL_RECOVERY) return 0;;
        MIGRATION_INFLIGHT|UPGRADE_INFLIGHT|RECOVERY_INFLIGHT) write_state NEEDS_LOCAL_RECOVERY; return;;
        RECOVERING) restore_known; return;;
        RECOVERY_APK_DONE)
            echo 'LAB_RESUME_POST_APK_NO_REPLAY'
            finish_restore; return;;
    esac
    rc=0; fresh || rc=$?
    [ "$rc" -ne 2 ] || return 1
    [ "$rc" -ne 0 ] || return 0
    case "$state" in
        ARMED|PROFILE_READY) write_state NEEDS_LOCAL_RECOVERY;;
        CANDIDATE_READY)
            if [ "$boot" != "$saved_boot" ]; then echo 'WATCHDOG_REASON BOOT_CHANGED'; else echo 'WATCHDOG_REASON DEADLINE'; fi
            write_state RECOVERING && restore_known;;
        *) return 1;;
    esac
}
case "$1" in
    seed|baseline) exec 9>&-; exec sh /mnt/lab/guest-original.sh "$1";;
    configure)
        optional "$C"; profile original >"$C"
        exec 9>&-; exec sh /mnt/lab/guest-original.sh configure;;
    stage-present|stage-absent)
        flock -x 9
        [ ! -e "$D" ] && [ ! -L "$D" ]
        for x in flock fsync uci apk jsonfilter; do command -v "$x" >/dev/null; done
        no_delta; regular "$C"; optional "$P"
        for f in /etc/apk/world /sbin/usteerd /etc/init.d/usteer; do regular "$f"; done
        if [ "$1" = stage-present ]; then printf '%s\n' 'disposable preexisting sidecar' >"$P"; else rm -f "$P"; fi
        (cd /mnt/lab; sha256sum -c verified-target.sha256)
        old=$(sha256sum "/mnt/lab/$old_name" | awk '{print $1}')
        new=$(sha256sum "/mnt/lab/$new_name" | awk '{print $1}')
        key=$(sha256sum /mnt/lab/trust/lab-public.pem | awk '{print $1}')
        target_stage "$D" /mnt/lab "$old" "$new" "$key"
        mkdir "$D/expected" "$D/delta" "$D/original-expected"
        profile original >"$D/original-expected/usteer"
        profile candidate >"$D/expected/usteer"
        uci -c "$D/original-expected" -t "$D/delta" export usteer >"$D/original.export"
        uci -c "$D/expected" -t "$D/delta" export usteer >"$D/expected.export"
        export_live >"$D/live.export"; cmp "$D/original.export" "$D/live.export"
        meta "$C" >"$D/original.meta"
        if [ "$1" = stage-present ]; then meta "$P" >"$D/sidecar.meta"; fi
        (cd "$D"; sha256sum backup.sha256 inputs.sha256 original.export expected.export original.meta >anchor; if [ -f sidecar.meta ]; then sha256sum sidecar.meta >>anchor; fi)
        binding=$(sha256sum "$D/anchor" | awk '{print $1}')
        saved_boot=$(boot_id); deadline=0; verify_stage; sync; write_state ORIGINAL_STAGED
        echo 'PASS ORIGINAL_STAGED_BEFORE_MIGRATION';;
    start)
        cat >/etc/init.d/r24-prep-lab <<'INIT'
#!/bin/sh /etc/rc.common
START=99
USE_PROCD=1
start_service() {
    # Reattach the read-only payload only in the disposable virt guest.
    [ "$(uname -m)" = aarch64 ] || return 1
    tr '\000' ' ' </proc/device-tree/model | grep -qi virt || return 1
    mkdir -p /mnt/lab || return 1
    if ! grep -E '^/dev/vda /mnt/lab ext4 ro[, ]' /proc/mounts >/dev/null; then
        mount -o ro /dev/vda /mnt/lab || return 1
    fi
    grep -E '^/dev/vda /mnt/lab ext4 ro[, ]' /proc/mounts >/dev/null || return 1
    [ -f /mnt/lab/APK_GUEST_LAB_ONLY ] && [ -f /mnt/lab/R24_PREP_INTEGRATION_ONLY ] || return 1
    procd_open_instance watchdog
    procd_set_param command /bin/sh /mnt/lab/guest.sh worker
    procd_set_param respawn 3600 1 3
    procd_close_instance
}
INIT
        chmod 755 /etc/init.d/r24-prep-lab
        exec 9>&-
        /etc/init.d/r24-prep-lab enable
        /etc/init.d/r24-prep-lab start;;
    worker)
        flock -x 9; read_state; verify_stage
        optional "$D/worker.log"; exec >>"$D/worker.log" 2>&1
        printf '%s %s %s\n' "$(boot_id)" "$$" "$binding" >"$D/ready.next"
        mv "$D/ready.next" "$D/ready"; flock -u 9
        while :; do flock -x 9; worker_tick; flock -u 9; sleep 1; done;;
    arm-short|arm-long)
        # Wait outside the lock for independent supervisor acknowledgement.
        i=0; while :; do
            flock -x 9; read_state
            if ready; then break; fi
            flock -u 9; i=$((i+1)); [ "$i" -lt 30 ]; sleep 1
        done
        [ "$state" = ORIGINAL_STAGED ]; verify_stage; target_verify_baseline "$D"
        saved_boot=$(boot_id); now=$(clock_cs)
        case "$1" in arm-short) deadline=$((now+9000));; *) deadline=$((now+30000));; esac
        write_state ARMED; echo 'PASS SUPERVISED_TRANSACTION_ARMED';;
    apply|apply-interrupt-migration)
        flock -x 9; read_state; [ "$state" = ARMED ]; ready; verify_stage; target_verify_baseline "$D"; fresh
        write_state MIGRATION_INFLIGHT
        for k in aggressiveness band_steering_interval link_measurement_interval; do uci set "usteer.@usteer[0].$k=0"; done
        uci set 'usteer.@usteer[0].suppress_btm_query_replies=1'
        uci set 'usteer.@usteer[0].target_measurement_enabled=0'
        uci set 'usteer.@usteer[0].load_balancing_threshold=0'
        uci commit usteer; fsync "$C"; fsync /etc/config
        export_live >"$D/live.export"; cmp "$D/expected.export" "$D/live.export"
        verify_stage
        if [ "$1" = apply-interrupt-migration ]; then
            echo 'LAB_STOP_AFTER_REAL_UCI_COMMIT'
            kill -KILL "$$"
            exit 1
        fi
        write_state PROFILE_READY
        plan candidate '(1/1) Upgrading usteer-ng (0.0.1-r1 -> 0.2.0-r24)'; ready; fresh
        write_state UPGRADE_INFLIGHT
        target_apk "$D" -vv add "$D/candidate.apk"
        verify_candidate; write_state CANDIDATE_READY
        echo 'PASS NATIVE_MIGRATION_AND_APK_HOOKS';;
    restart-worker|restart-worker-candidate)
        expected=ORIGINAL_STAGED
        [ "$1" != restart-worker-candidate ] || expected=CANDIDATE_READY
        i=0; while :; do
            flock -x 9; read_state; [ "$state" = "$expected" ]
            if ready; then break; fi
            flock -u 9; i=$((i+1)); [ "$i" -lt 30 ]; sleep 1
        done
        oldpid=$rp
        kill -KILL "$oldpid"; flock -u 9
        i=0; while :; do
            flock -x 9; read_state
            if ready && [ "$rp" != "$oldpid" ]; then break; fi
            flock -u 9; i=$((i+1)); [ "$i" -lt 30 ]; sleep 1
        done
        [ "$state" = "$expected" ]
        if [ "$expected" = CANDIDATE_READY ]; then
            verify_candidate; fresh
            echo 'PASS PROCD_RESPAWN_CANDIDATE_READY'
        else
            target_verify_baseline "$D"
            echo 'PASS PROCD_RESPAWN_BOUND_READY'
        fi;;
    prepare-reboot)
        flock -x 9; read_state; [ "$state" = CANDIDATE_READY ]; ready; verify_candidate; fresh
        [ "$(cat "$D/sidecar.state")" = absent ]
        : >"$D/test.stop-after-apk"; fsync "$D/test.stop-after-apk"; fsync "$D"
        echo 'PASS CANDIDATE_UNCONFIRMED_BEFORE_REBOOT';;
    wait-recovered|wait-reboot-recovered)
        i=0; while :; do
            flock -x 9; read_state
            if [ "$state" = RECOVERED ]; then break; fi
            [ "$state" != NEEDS_LOCAL_RECOVERY ]; flock -u 9
            i=$((i+1)); [ "$i" -lt 180 ]; sleep 2
        done
        target_verify_baseline "$D"; cat "$D/worker.log"
        [ "$(grep -Fxc R24_NATIVE_ROLLBACK_BEGIN "$D/worker.log")" -eq 1 ]
        [ "$(grep -Fxc R24_NATIVE_ROLLBACK_END "$D/worker.log")" -eq 1 ]
        if [ "$1" = wait-reboot-recovered ]; then
            [ "$(boot_id)" != "$saved_boot" ]
            [ "$(grep -Fxc 'WATCHDOG_REASON BOOT_CHANGED' "$D/worker.log")" -eq 1 ]
            [ "$(grep -Fxc LAB_STOP_AFTER_NATIVE_APK_CHECKPOINT "$D/worker.log")" -eq 1 ]
            [ "$(grep -Fxc LAB_RESUME_POST_APK_NO_REPLAY "$D/worker.log")" -eq 1 ]
            [ "$(cat "$D/sidecar.state")" = absent ] && [ ! -e "$P" ] && [ ! -L "$P" ] || exit 1
            echo 'PASS REBOOT_RECOVERY_POST_APK_RESPAWN_NO_REPLAY_ABSENT_SIDECAR'
        fi
        flock -u 9
        /etc/init.d/r24-prep-lab stop 9>&-
        /etc/init.d/r24-prep-lab disable 9>&-
        flock -x 9; read_state; [ "$state" = RECOVERED ]; [ ! -e "$S/recovered-first" ]
        mv "$D" "$S/recovered-first"
        if [ "$1" = wait-recovered ]; then echo 'PASS REAL_DEADLINE_RECOVERY_OBSERVED'; fi;;
    inspect-interrupted-migration)
        i=0; while :; do
            flock -x 9; read_state
            if [ "$state" = NEEDS_LOCAL_RECOVERY ]; then break; fi
            [ "$state" = MIGRATION_INFLIGHT ]; flock -u 9
            i=$((i+1)); [ "$i" -lt 30 ]; sleep 1
        done
        verify_stage; export_live >"$D/live.export"; cmp "$D/expected.export" "$D/live.export"
        if cmp -s "$D/baseline.config" "$C"; then exit 1; fi
        cmp "$D/baseline.elf" /sbin/usteerd; cmp "$D/baseline.init" /etc/init.d/usteer
        cmp "$D/baseline.world" /etc/apk/world
        target_packages "$D/current.packages"; cmp "$D/baseline.packages" "$D/current.packages"
        target_protected >"$D/current.protected"; cmp "$D/baseline.protected" "$D/current.protected"
        target_health "$D/current.effective"; cmp "$D/baseline.effective" "$D/current.effective"
        cmp "$D/baseline.sidecar" "$P"
        if grep -Fq R24_NATIVE_ROLLBACK_BEGIN "$D/worker.log"; then exit 1; fi
        echo 'PASS REAL_UCI_INTERRUPTION_REFUSES_APK_REPLAY'
        flock -u 9; /etc/init.d/r24-prep-lab stop 9>&-; /etc/init.d/r24-prep-lab disable 9>&-;;
    confirm)
        flock -x 9; read_state; [ "$state" = CANDIDATE_READY ]; ready; verify_candidate; fresh
        write_state CONFIRMED; echo 'PASS REAL_DEADLINE_EXPLICIT_CONFIRM';;
    confirmed)
        flock -x 9; read_state; [ "$state" = CONFIRMED ]; verify_candidate; flock -u 9; exec 9>&-
        /etc/init.d/r24-prep-lab stop; echo 'PASS CONFIRMED_CANDIDATE_OBSERVED';;
    *) exit 2;;
esac
