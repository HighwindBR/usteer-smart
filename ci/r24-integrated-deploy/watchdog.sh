#!/bin/sh
# Disposable QEMU guest only. Never deploy this prototype to a router.
set -eu
[ "$(uname -m)" = aarch64 ]
tr '\000' ' ' </proc/device-tree/model | grep -qi 'virt'
[ -f /root/apk-guest-lab/RECOVERY_LAB_ONLY ]
S=/root/apk-guest-lab
INIT=/etc/init.d/usteer
[ -f "$S/pending" ] || [ -f "$S/recovering.marker" ] || exit 0
# No concurrent APK operation: this bounded experiment requires a completed
# transaction marker. Interrupted-in-APK is deliberately not supported.
fail() { printf '%s\n' "FAIL $*" >"$S/recovery.result"; sync; exit 1; }
trap 'rc=$?; if [ "$rc" -ne 0 ] && [ ! -f "$S/recovery.result" ]; then printf "FAIL rc=%s\n" "$rc" >"$S/recovery.result"; sync; fi' EXIT
boot="$(cat /proc/sys/kernel/random/boot_id)"
armed_boot="$(cat "$S/armed.boot")"
reason=TIMEOUT
stage_write() {
  printf '%s\n' "$1" >"$S/stage.tmp"
  mv "$S/stage.tmp" "$S/stage"
  sync
}
pause_fixture() {
  # Simulated interruption boundary: never pause inside an APK invocation.
  [ -f "$S/test.pause" ] || return 0
  [ "$(cat "$S/test.pause")" = "$1" ] || return 0
  rm "$S/test.pause"
  printf '%s\n' "$1" >"$S/test.paused"
  sync
  echo "LAB_PAUSED $1"
  while :; do sleep 1; done
}
resume=0
if [ -f "$S/recovering.marker" ]; then
  [ ! -e "$S/pending" ] && [ ! -e "$S/confirmed.marker" ] || fail 'conflicting markers'
  [ -f "$S/worker.boot" ] && [ -f "$S/stage" ] || fail 'checkpoint missing'
  [ "$(cat "$S/worker.boot")" != "$boot" ] || fail 'same boot resume refused'
  case "$(cat "$S/stage")" in
    claimed) reason=RESUME_CLAIMED;;
    apk_done) reason=RESUME_APK_DONE;;
    *) fail 'unproven rollback checkpoint';;
  esac
  resume=1
else
  if [ "$boot" != "$armed_boot" ]; then
    reason=REBOOT
  else
    deadline="$(cat "$S/deadline")"
    while [ "$(awk '{print int($1)}' /proc/uptime)" -lt "$deadline" ]; do
      [ -f "$S/pending" ] || exit 0
      sleep 1
    done
  fi
  [ -f "$S/pending" ] || exit 0
fi
[ -f "$S/transaction.done" ] || fail 'transaction completion unproven'
verify_recovery() {
  [ -f "$S/rollback.apk" ] || fail 'rollback package missing'
  [ -f "$S/rollback.digest" ] && [ -f "$S/trust.digest" ] || fail 'staging digest missing'
  [ -f "$S/trust/lab-public.pem" ] || fail 'rollback public key missing'
  [ "$(sha256sum "$S/rollback.apk" | awk '{print $1}')" = "$(cat "$S/rollback.digest")" ] || fail 'rollback package digest mismatch'
  [ "$(sha256sum "$S/trust/lab-public.pem" | awk '{print $1}')" = "$(cat "$S/trust.digest")" ] || fail 'rollback public key digest mismatch'
  [ "$(find "$S/trust" -mindepth 1 -maxdepth 1 | wc -l)" -eq 1 ] || fail 'unexpected trust entries'
  if ! apk --keys-dir "$S/trust" --no-network verify "$S/rollback.apk"; then
    fail 'rollback signature verification failed'
  fi
  echo 'WATCHDOG_STRICT_PREFLIGHT_PASS'
}
verify_recovery
if [ "$resume" -eq 0 ]; then
  . "$S/claim.sh"
  if ! claim_pending "$S" recovering.marker; then
    echo "WATCHDOG_CLAIM_LOST_NO_MUTATION"
    exit 0
  fi
  printf '%s\n' "$boot" >"$S/worker.boot"
  stage_write claimed
else
  printf '%s\n' "$boot" >"$S/worker.boot"
  sync
fi
exec >>"$S/recovery.log" 2>&1
echo "WATCHDOG_RECOVERY_BEGIN reason=$reason boot=$boot stage=$(cat "$S/stage")"
a() { apk --keys-dir "$S/trust" --repositories-file /dev/null --no-network --no-cache --force-non-repository "$@"; }
case "$(cat "$S/stage")" in
  claimed)
    pause_fixture claimed
    # Persist uncertain state BEFORE the first package/config mutation.
    # Never retry an unproven APK write on reboot.
    verify_recovery
    stage_write apk_inflight
    cp -p "$S/baseline.config" /etc/config/usteer
    echo "WATCHDOG_APK_SIMULATION_BEGIN"
    a add --simulate "$S/rollback.apk"
    echo "WATCHDOG_APK_SIMULATION_END"
    echo "WATCHDOG_APK_APPLY_BEGIN"
    a -vv add "$S/rollback.apk"
    echo "WATCHDOG_APK_APPLY_END"
    stage_write apk_done
    pause_fixture apk_done
    ;;
  apk_done)
    echo 'WATCHDOG_SKIP_COMPLETED_APK'
    cmp "$S/baseline.elf" /sbin/usteerd
    cmp "$S/baseline.init" "$INIT"
    cmp "$S/baseline.config" /etc/config/usteer
    a info -v | sort >"$S/resume.packages"
    cmp "$S/baseline.packages" "$S/resume.packages"
    ;;
  *) fail 'unproven rollback checkpoint';;
esac
# Restore optional config sidecar to its original presence and bytes.
if [ -f "$S/sidecar.present" ]; then
  cp -p "$S/baseline.sidecar" /etc/config/usteer.apk-new
  cmp "$S/baseline.sidecar" /etc/config/usteer.apk-new
else
  rm -f /etc/config/usteer.apk-new
  [ ! -e /etc/config/usteer.apk-new ]
fi
cmp "$S/baseline.config" /etc/config/usteer
cmp "$S/baseline.init" "$INIT"
cmp "$S/baseline.elf" /sbin/usteerd
a info -v | sort >"$S/recovered.packages"
cmp "$S/baseline.packages" "$S/recovered.packages"
sort "$S/baseline.world" >"$S/original.sorted"
sort /etc/apk/world >"$S/recovered.sorted"
cmp "$S/original.sorted" "$S/recovered.sorted"
cp -p "$S/baseline.world" /etc/apk/world
cmp "$S/baseline.world" /etc/apk/world
n=0
until pidof usteerd >/dev/null && ubus -t 3 call usteer get_config >"$S/recovered.json"; do
  n=$((n+1)); [ "$n" -lt 45 ] || fail 'service not recovered'; sleep 2
done
p="$(pidof usteerd)"
case "$p" in *" "*) fail 'multiple daemon processes';; esac
cmp "/proc/$p/exe" /sbin/usteerd
"$INIT" enabled
sleep 5
[ "$(pidof usteerd)" = "$p" ]
ubus -t 3 call usteer get_config >"$S/recovered.json"
cmp "$S/baseline.effective" "$S/recovered.json"
sync
mv "$S/recovering.marker" "$S/recovered.marker"
printf '%s\n' "PASS $reason pid=$p" >"$S/recovery.result.tmp"
mv "$S/recovery.result.tmp" "$S/recovery.result"
sync
echo "WATCHDOG_RECOVERY_PASS reason=$reason pid=$p"
