#!/usr/bin/env bash
# CI ONLY: scratch-root APK smoke rehearsal; never target host or router DB.
# Synthetic old package, six synthetic dependency packages + unrelated keeper.
# REAL candidate APK from CI, with normal dependency resolution (NO bypass).
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# -eq 3 ]] || { echo "Usage: $0 SDK_APK CANDIDATE_APK EVIDENCE_DIR" >&2; exit 2; }
APK_BIN="$1"; CANDIDATE="$2"; OUT="$3"
[[ -x "$APK_BIN" && -f "$CANDIDATE" && -d "$OUT" ]] || exit 2
[[ "$(basename "$CANDIDATE")" == usteer-ng-0.2.0-r24.apk ]] || exit 2
[[ "$APK_BIN" == /* && "$CANDIDATE" == /* && "$OUT" == /* ]] || exit 2
WORK="$(mktemp -d)"
[[ "$WORK" == /tmp/* ]] || exit 2
trap 'rm -rf "$WORK"' EXIT
ROOT="$WORK/root"
mkdir -p "$ROOT/etc/apk" "$WORK/old/sbin" "$WORK/old/etc/config" \
         "$WORK/old/etc/init.d" "$WORK/keep/etc"
printf 'aarch64_cortex-a53\n' > "$ROOT/etc/apk/arch"
: > "$ROOT/etc/apk/repositories"
printf 'baseline-synthetic-usteerd\n' > "$WORK/old/sbin/usteerd"
printf 'config usteer synthetic-baseline\n' > "$WORK/old/etc/config/usteer"
printf '#!/bin/sh\n# synthetic init; not executed\n' > "$WORK/old/etc/init.d/usteer"
printf 'unrelated-package-survives\n' > "$WORK/keep/etc/w6x-keeper"
BASELINE="$WORK/usteer-2025.10.04~1d6524c6-r1.apk"
KEEP="$WORK/w6x-test-keeper-1-r1.apk"
"$APK_BIN" mkpkg --info name:usteer --info version:2025.10.04~1d6524c6-r1 \
    --info arch:aarch64_cortex-a53 --info license:MIT \
    --files "$WORK/old" --output "$BASELINE"
"$APK_BIN" mkpkg --info name:w6x-test-keeper --info version:1-r1 \
    --info arch:aarch64_cortex-a53 --info license:MIT \
    --files "$WORK/keep" --output "$KEEP"
# Candidate metadata explicitly requires these six ABI-named dependencies.
# They are placeholder packages, NOT real shared libraries or target ABI checks.
DEPS=(libblobmsg-json20260213 libc libjson-c5 libnl-tiny1 libubox20260213 libubus20251202)
PREREQ_APKS=()
for dep in "${DEPS[@]}"; do
    mkdir -p "$WORK/dep-$dep/etc"
    printf 'stub-only:%s\n' "$dep" > "$WORK/dep-$dep/etc/w6x-stub-$dep"
    pkg="$WORK/$dep-1-r1.apk"
    "$APK_BIN" mkpkg --info "name:$dep" --info version:1-r1 \
        --info arch:aarch64_cortex-a53 --info license:MIT \
        --files "$WORK/dep-$dep" --output "$pkg"
    PREREQ_APKS+=("$pkg")
done
# Every package operation uses ROOT created above: NEVER on active OS.
a() {
    "$APK_BIN" --root "$ROOT" --arch aarch64_cortex-a53 \
        --repositories-file /dev/null --no-network --no-cache \
        --allow-untrusted --force-non-repository "$@"
}
# Transaction-only flags: apk info does not accept commit/script options.
txn() { a add --no-scripts --no-commit-hooks "$@"; }
txdel() { a del --no-scripts --no-commit-hooks "$@"; }
snap() { a info -v | awk '{print $1}' | sort > "$1"; }
txn --initdb --usermode "${PREREQ_APKS[@]}" "$BASELINE" "$KEEP" > "$OUT/sandbox-seed.log" 2>&1
snap "$OUT/sandbox-before.txt"
grep -Fx 'usteer-2025.10.04~1d6524c6-r1' "$OUT/sandbox-before.txt" >/dev/null
grep -Fx 'w6x-test-keeper-1-r1' "$OUT/sandbox-before.txt" >/dev/null
for dep in "${DEPS[@]}"; do grep -Fx "$dep-1-r1" "$OUT/sandbox-before.txt" >/dev/null; done
[[ "$(wc -l < "$OUT/sandbox-before.txt")" -eq 8 ]]
cp "$ROOT/etc/config/usteer" "$WORK/config.backup"
cp "$ROOT/etc/init.d/usteer" "$WORK/init.backup"
cp "$ROOT/etc/apk/world" "$WORK/world.backup"
cp "$ROOT/sbin/usteerd" "$WORK/binary.backup"
sha256sum "$ROOT/sbin/usteerd" > "$OUT/sandbox-before-binary.sha256"
# The synthetic old package was installed from a file and is world-pinned
# by package hash. We test a deliberately NON-ATOMIC two-phase swap here.
# Do not use these removal/install steps on the physical W6x.
txdel --simulate usteer > "$OUT/sandbox-remove-old.plan" 2>&1
grep -E 'Purging usteer \(' "$OUT/sandbox-remove-old.plan" >/dev/null
[[ "$(grep -Ec '^\([0-9]+/[0-9]+\)' "$OUT/sandbox-remove-old.plan")" -eq 1 ]]
txdel usteer > "$OUT/sandbox-remove-old.log" 2>&1
snap "$OUT/sandbox-after-remove-old.txt"
[[ "$(wc -l < "$OUT/sandbox-after-remove-old.txt")" -eq 7 ]]
# Candidate dependencies resolve through six synthetic stubs, not real ABI.
txn --simulate "$CANDIDATE" > "$OUT/sandbox-install.plan" 2>&1
cat "$OUT/sandbox-install.plan"
grep -E 'Installing usteer-ng ' "$OUT/sandbox-install.plan" >/dev/null
[[ "$(grep -Ec '^\([0-9]+/[0-9]+\)' "$OUT/sandbox-install.plan")" -eq 1 ]]
txn "$CANDIDATE" > "$OUT/sandbox-install.log" 2>&1
snap "$OUT/sandbox-after-install.txt"
grep -Fx 'usteer-ng-0.2.0-r24' "$OUT/sandbox-after-install.txt" >/dev/null
grep -Fx 'w6x-test-keeper-1-r1' "$OUT/sandbox-after-install.txt" >/dev/null
for dep in "${DEPS[@]}"; do grep -Fx "$dep-1-r1" "$OUT/sandbox-after-install.txt" >/dev/null; done
[[ "$(wc -l < "$OUT/sandbox-after-install.txt")" -eq 8 ]]
[[ -s "$ROOT/sbin/usteerd" ]]
! cmp -s "$WORK/binary.backup" "$ROOT/sbin/usteerd"
txdel --simulate usteer-ng > "$OUT/sandbox-remove-new.plan" 2>&1
grep -E 'Purging usteer-ng \(' "$OUT/sandbox-remove-new.plan" >/dev/null
[[ "$(grep -Ec '^\([0-9]+/[0-9]+\)' "$OUT/sandbox-remove-new.plan")" -eq 1 ]]
txdel usteer-ng > "$OUT/sandbox-remove-new.log" 2>&1
snap "$OUT/sandbox-after-remove-new.txt"
[[ "$(wc -l < "$OUT/sandbox-after-remove-new.txt")" -eq 7 ]]
txn --simulate "$BASELINE" > "$OUT/sandbox-rollback.plan" 2>&1
cat "$OUT/sandbox-rollback.plan"
grep -E 'Installing usteer ' "$OUT/sandbox-rollback.plan" >/dev/null
[[ "$(grep -Ec '^\([0-9]+/[0-9]+\)' "$OUT/sandbox-rollback.plan")" -eq 1 ]]
txn "$BASELINE" > "$OUT/sandbox-rollback.log" 2>&1
cp "$WORK/config.backup" "$ROOT/etc/config/usteer"
cp "$WORK/init.backup" "$ROOT/etc/init.d/usteer"
cp "$WORK/world.backup" "$ROOT/etc/apk/world"
snap "$OUT/sandbox-after-rollback.txt"
cmp "$OUT/sandbox-before.txt" "$OUT/sandbox-after-rollback.txt"
cmp "$WORK/binary.backup" "$ROOT/sbin/usteerd"
cmp "$WORK/config.backup" "$ROOT/etc/config/usteer"
cmp "$WORK/init.backup" "$ROOT/etc/init.d/usteer"
cmp "$WORK/world.backup" "$ROOT/etc/apk/world"
printf 'unrelated-package-survives\n' | cmp - "$ROOT/etc/w6x-keeper"

# === RC2.13: controlled worker death and independent-coordinator recovery ===
# Only the isolated $ROOT is modified. The PARENT is the coordinator and
# spawns separate disposable child workers that die by SIGKILL at a checkpoint.
# This does NOT emulate loss of power, kernel crashes or a persistent watchdog.
baseline_digest="$(sha256sum "$BASELINE" | awk '{print $1}')"
candidate_digest="$(sha256sum "$CANDIDATE" | awk '{print $1}')"
backup_digest="$(cd "$WORK" && sha256sum config.backup init.backup world.backup binary.backup)"
backup_unchanged() {
    local actual
    actual="$(cd "$WORK" && sha256sum config.backup init.backup world.backup binary.backup)"
    [[ "$actual" == "$backup_digest" ]] || { echo "FAIL CLOSED: backup hash changed" >&2; return 1; }
    [[ "$(sha256sum "$BASELINE" | awk '{print $1}')" == "$baseline_digest" ]] ||
        { echo "FAIL CLOSED: synthetic rollback APK changed" >&2; return 1; }
    [[ "$(sha256sum "$CANDIDATE" | awk '{print $1}')" == "$candidate_digest" ]] ||
        { echo "FAIL CLOSED: candidate APK changed" >&2; return 1; }
}
assert_dependencies_and_keeper() {
    local snapshot="$1" dep
    grep -Fx 'w6x-test-keeper-1-r1' "$snapshot" >/dev/null || return 1
    for dep in libblobmsg-json20260213 libc libjson-c5 libnl-tiny1 libubox20260213 libubus20251202; do
        grep -Fx "$dep-1-r1" "$snapshot" >/dev/null || return 1
    done
    printf 'unrelated-package-survives\n' | cmp - "$ROOT/etc/w6x-keeper"
}
assert_restored() {
    local dest="$1"
    snap "$dest"
    cmp "$OUT/sandbox-before.txt" "$dest"
    cmp "$WORK/binary.backup" "$ROOT/sbin/usteerd"
    cmp "$WORK/config.backup" "$ROOT/etc/config/usteer"
    cmp "$WORK/init.backup" "$ROOT/etc/init.d/usteer"
    cmp "$WORK/world.backup" "$ROOT/etc/apk/world"
    assert_dependencies_and_keeper "$dest"
}
# A separate parent-coordinator inspects the ACTUAL database, not a writable
# checkpoint label. It refuses unfamiliar package changes and damaged backups
# before touching the isolated root.
restore_after_fault() {
    local snapshot="$OUT/sandbox-observed-before-recovery.txt"
    local has_old=0 has_new=0 num
    backup_unchanged || return 1
    snap "$snapshot"
    assert_dependencies_and_keeper "$snapshot" || return 1
    num="$(wc -l < "$snapshot")"
    if grep -Fx 'usteer-2025.10.04~1d6524c6-r1' "$snapshot" >/dev/null; then has_old=1; fi
    if grep -Fx 'usteer-ng-0.2.0-r24' "$snapshot" >/dev/null; then has_new=1; fi
    [[ "$has_old" != 1 || "$has_new" != 1 ]] || return 1
    if [[ "$has_old" == 0 && "$has_new" == 0 ]]; then
        [[ "$num" -eq 7 ]] || return 1
    else
        [[ "$num" -eq 8 ]] || return 1
    fi
    if [[ "$has_new" == 1 ]]; then
        txdel usteer-ng > "$OUT/sandbox-fault-undo-new.log" 2>&1 || return 1
    fi
    if [[ "$has_old" == 0 ]]; then
        txn "$BASELINE" > "$OUT/sandbox-fault-reinstall-old.log" 2>&1 || return 1
    fi
    cp "$WORK/config.backup" "$ROOT/etc/config/usteer"
    cp "$WORK/init.backup" "$ROOT/etc/init.d/usteer"
    cp "$WORK/world.backup" "$ROOT/etc/apk/world"
    assert_restored "$OUT/sandbox-recovered.txt"
}
fault_case() {
    local scenario="$1" rc=0 current="$OUT/sandbox-fault-$1.before"
    # The child has a separate process and abruptly dies AFTER the specified
    # package phase; no EXIT handler runs within the worker.
    if (
        case "$scenario" in
            after_old_removed)
                txdel usteer ;;
            after_new_installed)
                txdel usteer
                txn "$CANDIDATE" ;;
            after_new_removed)
                txdel usteer
                txn "$CANDIDATE"
                txdel usteer-ng ;;
            *) exit 99 ;;
        esac
        printf '%s\n' "$scenario" > "$OUT/sandbox-crash-checkpoint.txt"
        [[ "$BASHPID" != "$" ]] || exit 98
        kill -KILL "$BASHPID"
        exit 97
    ) > "$OUT/sandbox-worker-$scenario.log" 2>&1; then
        echo "FAIL: expected simulated worker death for $scenario" >&2
        return 1
    else
        rc=$?
    fi
    [[ "$rc" -eq 137 ]] || { echo "FAIL: wrong simulated death rc=$rc" >&2; return 1; }
    [[ "$(cat "$OUT/sandbox-crash-checkpoint.txt")" == "$scenario" ]] || return 1
    snap "$current"
    assert_dependencies_and_keeper "$current"
    if [[ "$scenario" == after_new_installed ]]; then
        # Fail closed: corrupt a backup and verify recovery rejects the
        # request WITHOUT changing installed package state.
        cp "$WORK/config.backup" "$WORK/config.backup.safe"
        printf 'tampered\n' > "$WORK/config.backup"
        if restore_after_fault; then
            echo "FAIL: restored with corrupted backup" >&2; return 1
        fi
        snap "$OUT/sandbox-after-rejected-recovery.txt"
        cmp "$current" "$OUT/sandbox-after-rejected-recovery.txt"
        mv "$WORK/config.backup.safe" "$WORK/config.backup"
        backup_unchanged
        echo "PASS: corrupted backup rejected without package mutation"
    fi
    restore_after_fault
    assert_restored "$OUT/sandbox-recovered-$scenario.txt"
    # Recovery must also be idempotent on an already-restored baseline.
    restore_after_fault
    assert_restored "$OUT/sandbox-idempotent-$scenario.txt"
    printf 'PASS: controlled SIGKILL at %s, package state recovered\n' "$scenario"
}
fault_case after_old_removed
fault_case after_new_installed
fault_case after_new_removed
printf 'PASS: fail-closed backup integrity and repeatable scratch-root rollback\n'
# RC2.14: the separate watcher only DECIDES; the surviving CI harness
# performs package recovery in the disposable root after observing expiry.
REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd -P)"
WATCHDIR="$WORK/rc214-watch"
mkdir -m 700 "$WATCHDIR"
TOKENFILE="$WORK/rc214-token"
(umask 077; head -c 32 /dev/urandom > "$TOKENFILE")
MONITOR="$REPO_ROOT/tools/w6x/rc2-lab-supervisor.py"
arm_rc=0
python3 "$MONITOR" arm "$WATCHDIR" --seal-key-file "$TOKENFILE" --timeout-ms 250 \
    --token-file "$TOKENFILE" > "$OUT/sandbox-watch-arm.log" 2>&1 || arm_rc=$?
[[ "$arm_rc" -eq 10 ]] || { echo "FAIL: lab watchdog did not arm" >&2; exit 1; }
python3 "$MONITOR" watch "$WATCHDIR" --seal-key-file "$TOKENFILE" --poll-ms 10 \
    > "$OUT/sandbox-watch-decision.log" 2>&1 &
watch_pid=$!
if (
    txdel usteer > "$OUT/sandbox-watch-worker.log" 2>&1
    kill -KILL "$BASHPID"
) 2>>"$OUT/sandbox-watch-worker.log"; then
    echo "FAIL: expected worker SIGKILL" >&2; exit 1
else
    worker_rc=$?
fi
[[ "$worker_rc" -eq 137 ]] || { echo "FAIL: SIGKILL rc=$worker_rc" >&2; exit 1; }
if wait "$watch_pid"; then
    echo "FAIL: expired watchdog returned confirmed" >&2; exit 1
else
    watch_rc=$?
fi
[[ "$watch_rc" -eq 20 ]] || { echo "FAIL: watchdog code=$watch_rc" >&2; exit 1; }
if python3 "$MONITOR" check "$WATCHDIR" --seal-key-file "$TOKENFILE" > "$OUT/sandbox-watch-restart.log" 2>&1; then
    echo "FAIL: persisted timeout returned confirmed" >&2; exit 1
else
    recheck_rc=$?
fi
[[ "$recheck_rc" -eq 20 ]] || exit 1
restore_after_fault
assert_restored "$OUT/sandbox-watch-restored.txt"
grep -Fx 'LAB supervisor state=rollback_required' "$OUT/sandbox-watch-decision.log"
echo "PASS: separate watchdog persisted timeout after killed worker"
echo "PASS: surviving test harness restored synthetic baseline after deadline"
# Valid confirmation must short-circuit future watch decisions.
WATCHOK="$WORK/rc214-confirm"
mkdir -m 700 "$WATCHOK"
confirm_arm_rc=0
python3 "$MONITOR" arm "$WATCHOK" --seal-key-file "$TOKENFILE" --timeout-ms 1500 \
    --token-file "$TOKENFILE" > "$OUT/sandbox-confirm-arm.log" 2>&1 || confirm_arm_rc=$?
[[ "$confirm_arm_rc" -eq 10 ]] || exit 1
python3 "$MONITOR" confirm "$WATCHOK" --seal-key-file "$TOKENFILE" --token-file "$TOKENFILE" \
    > "$OUT/sandbox-confirm-result.log" 2>&1
python3 "$MONITOR" watch "$WATCHOK" --seal-key-file "$TOKENFILE" --poll-ms 10 \
    >> "$OUT/sandbox-confirm-result.log" 2>&1
assert_restored "$OUT/sandbox-watch-confirm-no-mutation.txt"
echo "PASS: correct confirmation did not trigger package rollback"

# RC2.15 separate process directly executes the recovery; no Bash rollback
# function is invoked by the parent in this exercise. Lab /tmp usermode only.
RECOVERY_ACTOR="$REPO_ROOT/tools/w6x/rc2-lab-recovery.py"
config_hash="$(sha256sum "$WORK/config.backup" | cut -d' ' -f1)"
init_hash="$(sha256sum "$WORK/init.backup" | cut -d' ' -f1)"
world_hash="$(sha256sum "$WORK/world.backup" | cut -d' ' -f1)"
binary_hash="$(sha256sum "$WORK/binary.backup" | cut -d' ' -f1)"
actor_run() {
    python3 "$RECOVERY_ACTOR" --scratch "$WORK" --apk-bin "$APK_BIN" \
        --baseline "$BASELINE" --candidate "$CANDIDATE" \
        --journal "$1" --supervisor "$MONITOR" --seal-key-file "$TOKENFILE" \
        --sha-old "$baseline_digest" --sha-new "$candidate_digest" \
        --sha-config "$config_hash" --sha-init "$init_hash" \
        --sha-world "$world_hash" --sha-binary "$binary_hash" \
        --max-seconds 5 --poll-ms 20
}
arm_lab() {
    local rc=0
    python3 "$MONITOR" arm "$1" --seal-key-file "$TOKENFILE" --timeout-ms "$2" \
        --token-file "$TOKENFILE" > "$3" 2>&1 || rc=$?
    [[ "$rc" -eq 10 ]] || { echo "FAIL: watchdog arm returned $rc" >&2; return 1; }
}
RC215_DIR="$WORK/rc215-watch"
mkdir -m 700 "$RC215_DIR"
arm_lab "$RC215_DIR" 450 "$OUT/sandbox-rc215-arm.log"
actor_run "$RC215_DIR" > "$OUT/sandbox-rc215-auto.log" 2>&1 &
actor_pid=$!
if (
    txdel usteer > "$OUT/sandbox-rc215-worker.log" 2>&1
    kill -KILL "$BASHPID"
) 2>>"$OUT/sandbox-rc215-worker.log"; then
    echo "FAIL: simulated worker did not die" >&2; exit 1
else
    worker_status=$?
fi
[[ "$worker_status" -eq 137 ]] || { echo "FAIL: worker rc=$worker_status" >&2; exit 1; }
if ! wait "$actor_pid"; then
    cat "$OUT/sandbox-rc215-auto.log"
    echo "FAIL: recovery executor did not restore package" >&2
    exit 1
fi
grep -Fx 'PASS: independent lab actor restored the synthetic old APK' \
    "$OUT/sandbox-rc215-auto.log"
assert_restored "$OUT/sandbox-rc215-autonomous.txt"
echo "PASS: standalone recovery executor restored the old package without harness rollback"
# Re-running on the same expired journal is idempotent.
actor_run "$RC215_DIR" > "$OUT/sandbox-rc215-repeat.log" 2>&1
assert_restored "$OUT/sandbox-rc215-repeat.txt"
echo "PASS: standalone executor repeat left original state unchanged"
# Corruption must be rejected before any package mutation.
BAD_DIR="$WORK/rc215-bad"
mkdir -m 700 "$BAD_DIR"
arm_lab "$BAD_DIR" 80 "$OUT/sandbox-rc215-bad-arm.log"
txdel usteer > "$OUT/sandbox-rc215-bad-remove.log" 2>&1
snap "$OUT/sandbox-rc215-before-bad.txt"
cp "$WORK/config.backup" "$WORK/config.backup.safe"
printf 'tampered\n' > "$WORK/config.backup"
if actor_run "$BAD_DIR" > "$OUT/sandbox-rc215-bad.log" 2>&1; then
    echo "FAIL: recovery actor accepted corrupted backup" >&2; exit 1
else
    bad_status=$?
fi
[[ "$bad_status" -eq 21 ]] || exit 1
snap "$OUT/sandbox-rc215-after-bad.txt"
cmp "$OUT/sandbox-rc215-before-bad.txt" "$OUT/sandbox-rc215-after-bad.txt"
mv "$WORK/config.backup.safe" "$WORK/config.backup"
actor_run "$BAD_DIR" > "$OUT/sandbox-rc215-after-repair.log" 2>&1
assert_restored "$OUT/sandbox-rc215-after-repair.txt"
echo "PASS: standalone executor rejected tampering and recovered after backup repair"
# Confirmed journal prevents mutations by an entirely separate actor.
OK_DIR="$WORK/rc215-ok"
mkdir -m 700 "$OK_DIR"
arm_lab "$OK_DIR" 1500 "$OUT/sandbox-rc215-ok-arm.log"
python3 "$MONITOR" confirm "$OK_DIR" --seal-key-file "$TOKENFILE" --token-file "$TOKENFILE" \
    > "$OUT/sandbox-rc215-ok-confirm.log" 2>&1
actor_run "$OK_DIR" > "$OUT/sandbox-rc215-ok.log" 2>&1
grep -Fx 'PASS: confirmed journal; independent actor left APK unchanged' \
    "$OUT/sandbox-rc215-ok.log"
assert_restored "$OUT/sandbox-rc215-ok-unchanged.txt"
echo "PASS: standalone executor performed no package changes when confirmed"

# RC2.16 crash the autonomous executor itself, not just its installer worker.
# Each SIGKILL happens immediately AFTER a completed APK transaction.
# A new executor process must resume from the ACTUAL APK database.
RC216_A="$WORK/rc216-after-remove"
mkdir -m 700 "$RC216_A"
arm_lab "$RC216_A" 80 "$OUT/sandbox-rc216-after-remove-arm.log"
txdel usteer > "$OUT/sandbox-rc216-remove-old.log" 2>&1
txn "$CANDIDATE" > "$OUT/sandbox-rc216-add-new.log" 2>&1
if W6X_RC216_FAULT=after_remove_candidate actor_run "$RC216_A" \
    > "$OUT/sandbox-rc216-crash-remove.log" 2>&1; then
    echo "FAIL: actor unexpectedly survived fault after removing candidate" >&2; exit 1
else
    killed_rc=$?
fi
[[ "$killed_rc" -eq 137 ]] || { echo "FAIL: bad crash status $killed_rc" >&2; exit 1; }
snap "$OUT/sandbox-rc216-after-remove-observed.txt"
[[ "$(wc -l < "$OUT/sandbox-rc216-after-remove-observed.txt")" -eq 7 ]]
actor_run "$RC216_A" > "$OUT/sandbox-rc216-restarted-remove.log" 2>&1
assert_restored "$OUT/sandbox-rc216-after-remove-restored.txt"
echo "PASS: SIGKILL of executor after candidate removal; restart restores baseline"

RC216_B="$WORK/rc216-after-old"
mkdir -m 700 "$RC216_B"
arm_lab "$RC216_B" 80 "$OUT/sandbox-rc216-after-old-arm.log"
txdel usteer > "$OUT/sandbox-rc216-remove-old-again.log" 2>&1
if W6X_RC216_FAULT=after_restore_baseline actor_run "$RC216_B" \
    > "$OUT/sandbox-rc216-crash-old.log" 2>&1; then
    echo "FAIL: actor unexpectedly survived after reinstalling baseline" >&2; exit 1
else
    killed_rc=$?
fi
[[ "$killed_rc" -eq 137 ]] || { echo "FAIL: unexpected crash exit $killed_rc" >&2; exit 1; }
snap "$OUT/sandbox-rc216-after-old-observed.txt"
[[ "$(wc -l < "$OUT/sandbox-rc216-after-old-observed.txt")" -eq 8 ]]
# Deliberately leave world/config in the post-transaction state, until restart.
actor_run "$RC216_B" > "$OUT/sandbox-rc216-restarted-old.log" 2>&1
assert_restored "$OUT/sandbox-rc216-after-old-restored.txt"
echo "PASS: SIGKILL after baseline APK reinstall; restart restores files/world"

# Valid-looking forged confirmed state must not bypass an armed journal.
RC216_FORGED="$WORK/rc216-forged"
mkdir -m 700 "$RC216_FORGED"
arm_lab "$RC216_FORGED" 1000 "$OUT/sandbox-rc216-forged-arm.log"
python3 - "$RC216_FORGED/journal.json" <<'PY'
import json,sys
path=sys.argv[1]
with open(path) as f: record=json.load(f)
record["state"]="confirmed"
with open(path,"w") as f: json.dump(record,f)
PY
snap "$OUT/sandbox-rc216-before-forgery.txt"
if actor_run "$RC216_FORGED" > "$OUT/sandbox-rc216-forged-rejected.log" 2>&1; then
    echo "FAIL: forged journal bypassed the autonomous actor" >&2; exit 1
else
    rejected_rc=$?
fi
[[ "$rejected_rc" -eq 21 ]] || exit 1
grep -F 'journal MAC mismatch' "$OUT/sandbox-rc216-forged-rejected.log" >/dev/null
snap "$OUT/sandbox-rc216-after-forgery.txt"
cmp "$OUT/sandbox-rc216-before-forgery.txt" "$OUT/sandbox-rc216-after-forgery.txt"
assert_restored "$OUT/sandbox-rc216-forgery-safe.txt"
echo "PASS: altered valid-looking journal refused without APK state mutation"




cat > "$OUT/sandbox-scope.txt" <<'EOF'
PASS: scratch-root two-phase APK package switching and restoration.
PASS: three controlled worker SIGKILL checkpoints with parent recovery.
PASS: corrupted backup rejected; repeated recovery idempotent.
PASS: separate watchdog persisted timeout and prompted harness-only recovery.
PASS: early confirmation did not trigger package rollback.
PASS: independent lab executor restored synthetic baseline, idempotently.
PASS: corrupted backup refused without package mutation and confirmed journal no-op.
PASS: executor SIGKILL after candidate removal and old reinstall; restart recovered.
PASS: forged confirmed journal rejected without package mutation.
LIMITED: TWO SEPARATE remove/install operations, NOT atomic or crash-safe.
LIMITED: candidate is a real W6x ARM APK; previous package is synthetic.
LIMITED: the APK resolved six ABI-named dependencies using synthetic stubs;
         real target dependencies and library ABI remain UNVERIFIED.
NOT TESTED: power loss, independent watchdog, real W6x DB/keys/scripts, hostapd, radio,
network, production UCI layout, service watchdog, physical rollback.
BLOCKED: no physical W6x deployment authorized.
EOF
cat "$OUT/sandbox-scope.txt"
