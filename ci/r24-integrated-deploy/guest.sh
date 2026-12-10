#!/bin/sh
# Disposable ARM64 QEMU guest only. No network, no radio, no host paths.
set -eu
[ "$(uname -m)" = aarch64 ]
[ -r /proc/device-tree/model ]
tr '\000' ' ' </proc/device-tree/model | grep -qi 'virt'
grep -E '^/dev/vda /mnt/lab ext4 ro[, ]' /proc/mounts >/dev/null
[ -f /mnt/lab/APK_GUEST_LAB_ONLY ]
OLD=/mnt/lab/usteer-ng-0.0.1-r1.apk
NEW=/mnt/lab/usteer-ng-0.2.0-r24.apk
STATE=/root/apk-guest-lab
INIT=/etc/init.d/usteer
umask 077
mkdir -p "$STATE"
chmod 0700 "$STATE"
verify() {
  (cd /mnt/lab; sha256sum -c signed-inputs.sha256)
  printf '%s  %s\n' 'bfb4a9e64ae769dad1ca0ba934eacc128a860528294e4e5a1b472ea59131549c' "/mnt/lab/original/usteer-ng-0.0.1-r1.apk" '3888e35fe39da151db6f45066afd9c1175163fb73fd798838cb1bf72aec8cd66' "/mnt/lab/original/usteer-ng-0.2.0-r24.apk" | sha256sum -c -
}
a() {
  # Strict native verification: no --allow-untrusted.
  apk --keys-dir /mnt/lab/trust --repositories-file /dev/null --no-network --no-cache --force-non-repository "$@"
}
settle() {
  n=0
  until [ -f /root/apk-guest-s95 ]; do
    n=$((n+1)); [ "$n" -lt 150 ]; sleep 1
  done
}
health() {
  n=0
  until pidof usteerd >/dev/null && ubus -t 3 call usteer get_config >"$STATE/current.json"; do
    n=$((n+1)); [ "$n" -lt 45 ]; sleep 2
  done
  p="$(pidof usteerd)"
  case "$p" in *" "*) echo 'multiple usteerd processes'; exit 1;; esac
  [ -n "$p" ]
  # Running executable must match the on-disk package, not a deleted old ELF.
  cmp "/proc/$p/exe" /sbin/usteerd
  "$INIT" enabled
  ubus -t 3 call service list '{"name":"usteer","verbose":true}'
  cat "$STATE/current.json"
  echo "HEALTH pid=$p"
  sleep 5
  [ "$(pidof usteerd)" = "$p" ]
  ubus -t 3 call usteer get_config >"$STATE/current.json"
}
snapshot() {
  a info -v | sort >"$STATE/$1.packages"
  cp /etc/apk/world "$STATE/$1.world"
  sha256sum /sbin/usteerd /etc/init.d/usteer /etc/config/usteer
  cat "$STATE/$1.world"
  cat "$STATE/$1.packages"
}
transaction() {
  phase="$1"; pkg="$2"
  a verify "$pkg"
  echo "RESULT STRICT_UPGRADE_PREFLIGHT PASS phase=$phase"
  a add --simulate "$pkg" >"$STATE/$phase.plan" 2>&1 || { cat "$STATE/$phase.plan"; return 1; }
  cat "$STATE/$phase.plan"
  # No --no-scripts, no --no-commit-hooks, no manual init repair.
  a verify "$pkg"
  a -vv add "$pkg" >"$STATE/$phase.log" 2>&1 || { cat "$STATE/$phase.log"; return 1; }
  cat "$STATE/$phase.log"
  logread | tail -80 || :
}
verify
case "$1" in
seed)
  cp /etc/apk/arch "$STATE/original.arch"
  printf 'aarch64_cortex-a53\naarch64_generic\nall\n' >/etc/apk/arch
  transaction seed "$OLD"
  a info -v | grep -Fx 'usteer-ng-0.0.1-r1'
  printf '%s  %s\n' '9cae5d8dcc9e06f5330732c78a73f077363386c8852fcd8a4db70919705561ec' /sbin/usteerd | sha256sum -c -
  health
  ;;
configure)
  # Synthetic, no RF. Establish the same persistent input before both upgrades.
  uci set 'usteer.@usteer[0].local_mode=1'
  uci commit usteer
  "$INIT" restart
  health
  cp /etc/config/usteer "$STATE/baseline.config"
  cp /sbin/usteerd "$STATE/baseline.elf"
  cp /etc/init.d/usteer "$STATE/baseline.init"
  cp /etc/rc.local "$STATE/original.rc.local"
  sed -i '/^exit 0/i touch /root/apk-guest-s95' /etc/rc.local
  grep -q 'touch /root/apk-guest-s95' /etc/rc.local
  rm -f /root/apk-guest-s95
  ;;
baseline)
  settle
  health
  snapshot baseline
  cmp "$STATE/baseline.config" /etc/config/usteer
  ;;
upgrade)
  transaction upgrade "$NEW"
  ;;
candidate)
  a info -v | grep -Fx 'usteer-ng-0.2.0-r24'
  cmp "$STATE/baseline.config" /etc/config/usteer
  if cmp -s "$STATE/baseline.elf" /sbin/usteerd; then echo 'candidate ELF unchanged'; exit 1; fi
  health
  # Require the persistent local mode to appear in effective r24 JSON.
  jsonfilter -i "$STATE/current.json" -e '@.local_mode' | grep -Ex 'true|1'
  snapshot candidate
  sed '/^usteer-ng-/d' "$STATE/baseline.packages" >"$STATE/base.other"
  sed '/^usteer-ng-/d' "$STATE/candidate.packages" >"$STATE/new.other"
  cmp "$STATE/base.other" "$STATE/new.other"
  ;;
downgrade)
  transaction downgrade "$OLD"
  ;;
restored|restored_boot)
  if [ "$1" = restored_boot ]; then settle; fi
  health
  cmp "$STATE/baseline.elf" /sbin/usteerd
  cmp "$STATE/baseline.init" /etc/init.d/usteer
  cmp "$STATE/baseline.config" /etc/config/usteer
  snapshot "$1"
  cmp "$STATE/baseline.packages" "$STATE/$1.packages"
  sort "$STATE/baseline.world" >"$STATE/base.sorted"
  sort "$STATE/$1.world" >"$STATE/current.sorted"
  cmp "$STATE/base.sorted" "$STATE/current.sorted"
  if [ "$1" = restored ]; then rm -f /root/apk-guest-s95; fi
  ;;

arm_timeout|arm_boot|arm_missing|arm_confirm|arm_fault|arm_claimed|arm_apk_done)
  [ ! -e "$STATE/pending" ]
  [ ! -e "$STATE/recovering.marker" ]
  a info -v | grep -Fx 'usteer-ng-0.0.1-r1'
  health
  cp "$STATE/current.json" "$STATE/baseline.effective"
  a verify "$OLD"
  a verify "$NEW"
  cp "$OLD" "$STATE/rollback.apk"
  mkdir -p "$STATE/trust"
  chmod 0700 "$STATE/trust"
  cp /mnt/lab/trust/lab-public.pem "$STATE/trust/lab-public.pem"
  chmod 0600 "$STATE/rollback.apk" "$STATE/trust/lab-public.pem"
  sha256sum "$OLD" | awk '{print $1}' >"$STATE/rollback.digest"
  sha256sum /mnt/lab/trust/lab-public.pem | awk '{print $1}' >"$STATE/trust.digest"
  [ "$(sha256sum "$STATE/rollback.apk" | awk '{print $1}')" = "$(cat "$STATE/rollback.digest")" ]
  [ "$(sha256sum "$STATE/trust/lab-public.pem" | awk '{print $1}')" = "$(cat "$STATE/trust.digest")" ]
  apk --keys-dir "$STATE/trust" --no-network verify "$STATE/rollback.apk"
  echo 'RESULT PERSISTENT_SIGNED_ROLLBACK_STAGED PASS'
  cp /mnt/lab/watchdog.sh "$STATE/watchdog.sh"
  cp /mnt/lab/claim.sh "$STATE/claim.sh"
  cp /mnt/lab/recovery-init.sh /etc/init.d/apk-lab-recovery
  chmod 0755 /etc/init.d/apk-lab-recovery
  touch "$STATE/RECOVERY_LAB_ONLY"
  /etc/init.d/apk-lab-recovery enable
  rm -f "$STATE/recovery.result" "$STATE/recovery.log" "$STATE/recovered.marker" "$STATE/confirmed.marker" "$STATE/transaction.done" "$STATE/sidecar.present" "$STATE/baseline.sidecar"
  if [ "$1" = arm_timeout ] || [ "$1" = arm_missing ] || [ "$1" = arm_confirm ] || [ "$1" = arm_fault ] || [ "$1" = arm_claimed ] || [ "$1" = arm_apk_done ]; then
    rm -f /etc/config/usteer.apk-new
    case "$1" in
      arm_missing) duration=30;;
      arm_confirm|arm_fault|arm_claimed|arm_apk_done) duration=90;;
      *) duration=90;;
    esac
  else
    printf '%s\n' 'synthetic preexisting sidecar - laboratory only' >/etc/config/usteer.apk-new
    cp -p /etc/config/usteer.apk-new "$STATE/baseline.sidecar"
    touch "$STATE/sidecar.present"
    duration=600
  fi
  rm -f "$STATE/stage" "$STATE/stage.tmp" "$STATE/worker.boot" "$STATE/test.pause" "$STATE/test.paused"
  case "$1" in
    arm_claimed) echo claimed >"$STATE/test.pause";;
    arm_apk_done) echo apk_done >"$STATE/test.pause";;
  esac
  cat /proc/sys/kernel/random/boot_id >"$STATE/armed.boot"
  echo "$(( $(awk '{print int($1)}' /proc/uptime) + duration ))" >"$STATE/deadline"
  sync
  touch "$STATE/pending"
  sync
  /etc/init.d/apk-lab-recovery start
  echo "RECOVERY_ARMED $1"
  ubus -t 3 call service list '{"name":"apk-lab-recovery","verbose":true}'
  ;;
upgrade_recovery)
  [ -f "$STATE/pending" ]
  transaction upgrade "$NEW"
  touch "$STATE/transaction.done"
  sync
  ;;
candidate_recovery)
  [ -f "$STATE/pending" ]
  a info -v | grep -Fx 'usteer-ng-0.2.0-r24'
  health
  jsonfilter -i "$STATE/current.json" -e '@.local_mode' | grep -Ex 'true|1'
  cmp "$STATE/baseline.config" /etc/config/usteer
  [ -f /etc/config/usteer.apk-new ]
  echo "RECOVERY_CANDIDATE_HEALTHY"
  ;;
wait_timeout|wait_boot)
  expected=TIMEOUT
  if [ "$1" = wait_boot ]; then expected=REBOOT; settle; fi
  n=0
  until [ -f "$STATE/recovery.result" ]; do
    n=$((n+1)); [ "$n" -lt 180 ]; sleep 2
  done
  cat "$STATE/recovery.log" "$STATE/recovery.result"
  grep -q "^PASS $expected pid=" "$STATE/recovery.result"
  [ ! -e "$STATE/pending" ]
  [ -f "$STATE/recovered.marker" ]
  [ ! -e "$STATE/recovering.marker" ]
  health
  cmp "$STATE/baseline.effective" "$STATE/current.json"
  cmp "$STATE/baseline.world" /etc/apk/world
  if [ "$expected" = TIMEOUT ]; then
    [ ! -e /etc/config/usteer.apk-new ]
    rm -f /root/apk-guest-s95
  else
    cmp "$STATE/baseline.sidecar" /etc/config/usteer.apk-new
  fi
  echo "RESULT AUTONOMOUS_RECOVERY_$expected PASS"
  ;;

wait_missing)
  # No upgrade requested: completion marker must be absent. A timeout must
  # refuse mutation and retain the pending state, not advertise recovery.
  [ ! -f "$STATE/transaction.done" ]
  n=0
  until [ -f "$STATE/recovery.result" ]; do
    n=$((n+1)); [ "$n" -lt 90 ]; sleep 2
  done
  cat "$STATE/recovery.result"
  grep -Fx 'FAIL transaction completion unproven' "$STATE/recovery.result"
  [ -f "$STATE/pending" ]
  [ ! -e "$STATE/recovered.marker" ]
  a info -v | sort >"$STATE/missing.packages"
  cmp "$STATE/baseline.packages" "$STATE/missing.packages"
  cmp "$STATE/baseline.config" /etc/config/usteer
  cmp "$STATE/baseline.elf" /sbin/usteerd
  cmp "$STATE/baseline.world" /etc/apk/world
  health
  cmp "$STATE/baseline.effective" "$STATE/current.json"
  echo 'RESULT MISSING_COMPLETION_REFUSAL PASS'
  # Explicit fixture-only reset, NOT a production recovery procedure.
  /etc/init.d/apk-lab-recovery stop
  mv "$STATE/pending" "$STATE/negative-control.marker"
  sync
  ;;
confirm_early)
  # Early-confirmation positive control ONLY; not a race-safe commit protocol.
  # The margin is deliberate: do not claim concurrent timeout/confirm safety.
  [ -f "$STATE/pending" ]
  [ -f "$STATE/transaction.done" ]
  [ "$(cat "$STATE/armed.boot")" = "$(cat /proc/sys/kernel/random/boot_id)" ]
  a info -v | grep -Fx 'usteer-ng-0.2.0-r24'
  health
  jsonfilter -i "$STATE/current.json" -e '@.local_mode' | grep -Ex 'true|1'
  cmp "$STATE/baseline.config" /etc/config/usteer
  deadline="$(cat "$STATE/deadline")"
  now="$(awk '{print int($1)}' /proc/uptime)"
  [ "$((deadline-now))" -ge 20 ]
  cp -p /sbin/usteerd "$STATE/confirmed.elf"
  cp -p /etc/config/usteer "$STATE/confirmed.config"
  cp -p /etc/apk/world "$STATE/confirmed.world"
  cp "$STATE/current.json" "$STATE/confirmed.effective"
  a info -v | sort >"$STATE/confirmed.packages"
  now="$(awk '{print int($1)}' /proc/uptime)"
  [ "$((deadline-now))" -ge 15 ]
  sync
  . "$STATE/claim.sh"
  claim_pending "$STATE" confirmed.marker
  sync
  [ ! -e "$STATE/recovery.result" ]
  echo "RESULT EARLY_CONFIRMATION_MARKER PASS deadline=$deadline now=$now"
  ;;
confirmed_timeout|confirmed_boot)
  if [ "$1" = confirmed_timeout ]; then
    deadline="$(cat "$STATE/deadline")"
    while [ "$(awk '{print int($1)}' /proc/uptime)" -le "$((deadline+5))" ]; do sleep 1; done
  else
    settle
  fi
  [ -f "$STATE/confirmed.marker" ]
  [ ! -e "$STATE/pending" ]
  [ ! -e "$STATE/recovered.marker" ]
  [ ! -e "$STATE/recovering.marker" ]
  [ ! -e "$STATE/recovery.result" ]
  [ ! -e "$STATE/recovery.log" ]
  a info -v | sort >"$STATE/confirmed.current.packages"
  cmp "$STATE/confirmed.packages" "$STATE/confirmed.current.packages"
  grep -Fx 'usteer-ng-0.2.0-r24' "$STATE/confirmed.current.packages"
  cmp "$STATE/confirmed.elf" /sbin/usteerd
  cmp "$STATE/confirmed.config" /etc/config/usteer
  cmp "$STATE/confirmed.world" /etc/apk/world
  health
  cmp "$STATE/confirmed.effective" "$STATE/current.json"
  echo "RESULT $1 PASS"
  if [ "$1" = confirmed_timeout ]; then rm -f /root/apk-guest-s95; fi
  ;;

fault_missing)
  # A completed, healthy candidate is installed. Damage ONLY disposable
  # recovery copy, never pinned read-only inputs or actual package database.
  [ -f "$STATE/transaction.done" ]
  [ -f "$STATE/pending" ]
  health
  pidof usteerd >"$STATE/fault.pid"
  cp "$STATE/current.json" "$STATE/fault.effective"
  cp -p /sbin/usteerd "$STATE/fault.elf"
  cp -p /etc/init.d/usteer "$STATE/fault.init"
  cp -p /etc/config/usteer "$STATE/fault.config"
  cp -p /etc/config/usteer.apk-new "$STATE/fault.sidecar"
  cp -p /etc/apk/world "$STATE/fault.world"
  a info -v | sort >"$STATE/fault.packages"
  grep -Fx 'usteer-ng-0.2.0-r24' "$STATE/fault.packages"
  [ "$(($(cat "$STATE/deadline")-$(awk '{print int($1)}' /proc/uptime)))" -ge 15 ]
  rm "$STATE/rollback.apk"
  sync
  ;;
verify_fault_missing|verify_fault_corrupt)
  expected='rollback package missing'
  if [ "$1" = verify_fault_corrupt ]; then expected='rollback package digest mismatch'; fi
  n=0
  until [ -f "$STATE/recovery.result" ]; do
    n=$((n+1)); [ "$n" -lt 90 ]; sleep 2
  done
  cat "$STATE/recovery.result"
  grep -Fx "FAIL $expected" "$STATE/recovery.result"
  [ -f "$STATE/pending" ]
  [ ! -e "$STATE/recovering.marker" ]
  [ ! -e "$STATE/recovered.marker" ]
  [ ! -e "$STATE/recovery.log" ]
  a info -v | sort >"$STATE/fault.current"
  cmp "$STATE/fault.packages" "$STATE/fault.current"
  cmp "$STATE/fault.elf" /sbin/usteerd
  cmp "$STATE/fault.init" /etc/init.d/usteer
  cmp "$STATE/fault.config" /etc/config/usteer
  cmp "$STATE/fault.sidecar" /etc/config/usteer.apk-new
  cmp "$STATE/fault.world" /etc/apk/world
  health
  cmp "$STATE/fault.effective" "$STATE/current.json"
  [ "$(pidof usteerd)" = "$(cat "$STATE/fault.pid")" ]
  echo "RESULT $1 PASS"
  # Explicit operator-assisted lab repair, not autonomous fault repair.
  /etc/init.d/apk-lab-recovery stop
  mv "$STATE/recovery.result" "$STATE/$1.result"
  if [ "$1" = verify_fault_missing ]; then
    head -c 128 "$OLD" >"$STATE/rollback.apk"
  else
    cp -p "$OLD" "$STATE/rollback.apk"
  fi
  sync
  /etc/init.d/apk-lab-recovery start
  ;;

pause_claimed|pause_apk_done)
  expected=claimed
  if [ "$1" = pause_apk_done ]; then expected=apk_done; fi
  n=0
  until [ -f "$STATE/test.paused" ]; do
    n=$((n+1)); [ "$n" -lt 180 ]; sleep 2
  done
  grep -Fx "$expected" "$STATE/test.paused"
  grep -Fx "$expected" "$STATE/stage"
  [ -f "$STATE/recovering.marker" ]
  [ ! -e "$STATE/pending" ]
  [ ! -e "$STATE/recovered.marker" ]
  [ ! -e "$STATE/recovery.result" ]
  grep -Fx "$(cat /proc/sys/kernel/random/boot_id)" "$STATE/worker.boot"
  if [ "$expected" = claimed ]; then
    a info -v | grep -Fx 'usteer-ng-0.2.0-r24'
    if cmp -s "$STATE/baseline.elf" /sbin/usteerd; then exit 1; fi
  else
    a info -v | grep -Fx 'usteer-ng-0.0.1-r1'
    cmp "$STATE/baseline.elf" /sbin/usteerd
  fi
  health
  cat "$STATE/recovery.log"
  rm -f /root/apk-guest-s95
  sync
  echo "RESULT PAUSED_$expected PASS"
  ;;
resume_claimed|resume_apk_done)
  settle
  expected=RESUME_CLAIMED
  if [ "$1" = resume_apk_done ]; then expected=RESUME_APK_DONE; fi
  n=0
  until [ -f "$STATE/recovery.result" ]; do
    n=$((n+1)); [ "$n" -lt 180 ]; sleep 2
  done
  cat "$STATE/recovery.log" "$STATE/recovery.result"
  grep -q "^PASS $expected pid=" "$STATE/recovery.result"
  [ -f "$STATE/recovered.marker" ]
  [ ! -e "$STATE/recovering.marker" ]
  [ ! -e "$STATE/pending" ]
  [ ! -e "$STATE/confirmed.marker" ]
  if [ "$expected" = RESUME_APK_DONE ]; then
    grep -Fx 'WATCHDOG_SKIP_COMPLETED_APK' "$STATE/recovery.log"
  else
    if grep -q 'WATCHDOG_SKIP_COMPLETED_APK' "$STATE/recovery.log"; then exit 1; fi
  fi
  # APK prints "Downgrading" during both simulation and real application.
  # Require one simulation, one real call, one actual post-upgrade hook.
  for marker in WATCHDOG_APK_SIMULATION_BEGIN WATCHDOG_APK_SIMULATION_END WATCHDOG_APK_APPLY_BEGIN WATCHDOG_APK_APPLY_END; do
    count="$(grep -Fxc "$marker" "$STATE/recovery.log" || :)"
    [ "$count" -eq 1 ] || { echo "FAIL marker=$marker count=$count"; exit 1; }
  done
  count="$(grep -Ec '^[[:space:]]*Executing usteer-ng-0\.0\.1-r1\.post-upgrade[[:space:]]*$' "$STATE/recovery.log" || :)"
  [ "$count" -eq 1 ] || { echo "FAIL real downgrade hook count=$count"; exit 1; }
  echo 'RESULT EXACTLY_ONE_APK_APPLICATION_AND_HOOK PASS'
  health
  cmp "$STATE/baseline.elf" /sbin/usteerd
  cmp "$STATE/baseline.init" "$INIT"
  cmp "$STATE/baseline.config" /etc/config/usteer
  cmp "$STATE/baseline.effective" "$STATE/current.json"
  cmp "$STATE/baseline.world" /etc/apk/world
  a info -v | sort >"$STATE/resumed.packages"
  cmp "$STATE/baseline.packages" "$STATE/resumed.packages"
  [ ! -e /etc/config/usteer.apk-new ]
  echo "RESULT $expected PASS"
  ;;

fixture_inflight)
  # SYNTHETIC uncertain checkpoint ONLY. The live APK has NOT been interrupted.
  # Watchdog remains paused before package mutation until the controlled reboot.
  grep -Fx claimed "$STATE/test.paused"
  grep -Fx claimed "$STATE/stage"
  [ -f "$STATE/recovering.marker" ]
  [ ! -e "$STATE/pending" ]
  [ ! -e "$STATE/recovery.result" ]
  if grep -Fq 'WATCHDOG_APK_APPLY_BEGIN' "$STATE/recovery.log"; then exit 1; fi
  health
  cp "$STATE/current.json" "$STATE/uncertain.effective"
  cp -p /sbin/usteerd "$STATE/uncertain.elf"
  cp -p /etc/init.d/usteer "$STATE/uncertain.init"
  cp -p /etc/config/usteer "$STATE/uncertain.config"
  cp -p /etc/config/usteer.apk-new "$STATE/uncertain.sidecar"
  cp -p /etc/apk/world "$STATE/uncertain.world"
  a info -v | sort >"$STATE/uncertain.packages"
  grep -Fx 'usteer-ng-0.2.0-r24' "$STATE/uncertain.packages"
  printf '%s\n' apk_inflight >"$STATE/stage.tmp"
  mv "$STATE/stage.tmp" "$STATE/stage"
  rm -f /root/apk-guest-s95
  sync
  echo 'RESULT SYNTHETIC_INFLIGHT_PREPARED PASS'
  ;;
verify_inflight_refusal)
  settle
  n=0
  until [ -f "$STATE/recovery.result" ]; do
    n=$((n+1)); [ "$n" -lt 90 ]; sleep 2
  done
  cat "$STATE/recovery.result" "$STATE/recovery.log"
  grep -Fx 'FAIL unproven rollback checkpoint' "$STATE/recovery.result"
  grep -Fx apk_inflight "$STATE/stage"
  [ -f "$STATE/recovering.marker" ]
  [ ! -e "$STATE/pending" ]
  [ ! -e "$STATE/recovered.marker" ]
  [ ! -e "$STATE/confirmed.marker" ]
  [ "$(cat "$STATE/worker.boot")" != "$(cat /proc/sys/kernel/random/boot_id)" ]
  if grep -Fq 'WATCHDOG_APK_APPLY_BEGIN' "$STATE/recovery.log"; then exit 1; fi
  a info -v | sort >"$STATE/uncertain.current"
  cmp "$STATE/uncertain.packages" "$STATE/uncertain.current"
  cmp "$STATE/uncertain.elf" /sbin/usteerd
  cmp "$STATE/uncertain.init" /etc/init.d/usteer
  cmp "$STATE/uncertain.config" /etc/config/usteer
  cmp "$STATE/uncertain.sidecar" /etc/config/usteer.apk-new
  cmp "$STATE/uncertain.world" /etc/apk/world
  health
  cmp "$STATE/uncertain.effective" "$STATE/current.json"
  echo 'RESULT SYNTHETIC_INFLIGHT_REFUSAL_NO_MUTATION PASS'
  # Fixture reset ONLY: the controlled pause proves no mutation took place.
  # Never infer this or rewrite an uncertain checkpoint on a real router.
  /etc/init.d/apk-lab-recovery stop
  mv "$STATE/recovery.result" "$STATE/inflight-refusal.result"
  printf '%s\n' claimed >"$STATE/stage.tmp"
  mv "$STATE/stage.tmp" "$STATE/stage"
  sync
  /etc/init.d/apk-lab-recovery start
  ;;
claim_matrix)
  sh /mnt/lab/claim-test.sh
  ;;
*) exit 2;;
esac
echo "RESULT APK_GUEST_PHASE_$1 PASS"
