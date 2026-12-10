#!/bin/sh
# Disposable QEMU guest only. Never deploy this prototype to a router.
set -eu
[ "$(uname -m)" = aarch64 ]
tr '\000' ' ' </proc/device-tree/model | grep -qi 'virt'
[ -f /root/apk-guest-lab/RECOVERY_LAB_ONLY ]
S=/root/apk-guest-lab
INIT=/etc/init.d/usteer
[ -f "$S/pending" ] || exit 0
# No concurrent APK operation: this bounded experiment requires a completed
# transaction marker. Interrupted-in-APK is deliberately not supported.
fail() { printf '%s\n' "FAIL $*" >"$S/recovery.result"; sync; exit 1; }
trap 'rc=$?; if [ "$rc" -ne 0 ] && [ ! -f "$S/recovery.result" ]; then printf "FAIL rc=%s\n" "$rc" >"$S/recovery.result"; sync; fi' EXIT
boot="$(cat /proc/sys/kernel/random/boot_id)"
armed_boot="$(cat "$S/armed.boot")"
reason=TIMEOUT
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
[ -f "$S/transaction.done" ] || fail 'transaction completion unproven'
[ -f "$S/rollback.apk" ] || fail 'rollback package missing'
if ! printf '%s  %s\n' 'bfb4a9e64ae769dad1ca0ba934eacc128a860528294e4e5a1b472ea59131549c' "$S/rollback.apk" | sha256sum -c -; then
  fail 'rollback package digest mismatch'
fi
# Exclusive decision before ANY package or configuration mutation.
. "$S/claim.sh"
if ! claim_pending "$S" recovering.marker; then
  echo "WATCHDOG_CLAIM_LOST_NO_MUTATION"
  exit 0
fi
sync
# Retain evidence on any error; a recovering marker is not success.
# Interrupted recovery remains deliberately unsupported in this prototype.
exec >"$S/recovery.log" 2>&1
echo "WATCHDOG_RECOVERY_BEGIN reason=$reason boot=$boot"
a() { apk --repositories-file /dev/null --no-network --no-cache --allow-untrusted --force-non-repository "$@"; }
cp -p "$S/baseline.config" /etc/config/usteer
a add --simulate "$S/rollback.apk"
a -vv add "$S/rollback.apk"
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
