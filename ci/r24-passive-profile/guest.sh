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
mkdir -p "$STATE"
verify() {
  (cd /mnt/lab; sha256sum -c signed-inputs.sha256)
  printf '%s  %s\n' 'bfb4a9e64ae769dad1ca0ba934eacc128a860528294e4e5a1b472ea59131549c' "/mnt/lab/original/usteer-ng-0.0.1-r1.apk" '3888e35fe39da151db6f45066afd9c1175163fb73fd798838cb1bf72aec8cd66' "/mnt/lab/original/usteer-ng-0.2.0-r24.apk" | sha256sum -c -
}
a() {
  # Strict native verification: no --allow-untrusted.
  apk --keys-dir /mnt/lab/trust --repositories-file /dev/null --no-network --no-cache --force-non-repository "$@"
}
bad_apk() {
  keys="$1"; shift
  apk --keys-dir "$keys" --repositories-file /dev/null --no-network --no-cache --force-non-repository "$@"
}
reject() {
  label="$1"; keys="$2"; shift 2
  rc=0
  bad_apk "$keys" "$@" >"$STATE/reject.$label.log" 2>&1 || rc=$?
  cat "$STATE/reject.$label.log"
  [ "$rc" -ne 0 ] || { echo "FAIL accepted $label"; exit 1; }
  echo "RESULT NATIVE_REJECT_$label PASS rc=$rc"
}
# Lab-only preflight gate. The exact file and keys are on the read-only
# payload mount. Verify full package BEFORE entering mutating APK code.
checked_add() {
  local keys="$1" pkg="$2" rc=0
  bad_apk "$keys" verify "$pkg" || rc=$?
  if [ "$rc" -ne 0 ]; then
    echo "PREFLIGHT_REJECT rc=$rc"
    return "$rc"
  fi
  echo 'PREFLIGHT_ACCEPT'
  echo 'APK_MUTATING_ADD_BEGIN'
  bad_apk "$keys" -vv add "$pkg"
}
reject_checked_add() {
  local label="$1" keys="$2" pkg="$3" rc=0
  checked_add "$keys" "$pkg" >"$STATE/reject.$label.log" 2>&1 || rc=$?
  cat "$STATE/reject.$label.log"
  [ "$rc" -ne 0 ] || { echo "FAIL accepted $label"; exit 1; }
  grep -q '^PREFLIGHT_REJECT rc=' "$STATE/reject.$label.log"
  if grep -Eq '^APK_MUTATING_ADD_BEGIN|^PREFLIGHT_ACCEPT' "$STATE/reject.$label.log"; then
    echo "FAIL mutation gate reached $label"; exit 1
  fi
  echo "RESULT CHECKED_ADD_REJECT_$label PASS rc=$rc"
}
assert_uninstalled() {
  a info -v | sort >"$STATE/reject.after.packages"
  cmp "$STATE/reject.before.packages" "$STATE/reject.after.packages"
  cmp "$STATE/reject.before.world" /etc/apk/world
  [ ! -e /sbin/usteerd ]
  [ ! -e /etc/init.d/usteer ]
  [ ! -e /etc/config/usteer ]
  [ ! -e /etc/config/usteer.apk-new ]
  if pidof usteerd >/dev/null; then echo 'FAIL daemon present'; exit 1; fi
}
assert_baseline_unchanged() {
  a info -v | sort >"$STATE/reject.upgrade.packages"
  cmp "$STATE/baseline.packages" "$STATE/reject.upgrade.packages"
  cmp "$STATE/baseline.world" /etc/apk/world
  cmp "$STATE/baseline.elf" /sbin/usteerd
  cmp "$STATE/baseline.init" /etc/init.d/usteer
  cmp "$STATE/baseline.config" /etc/config/usteer
  if [ -f "$STATE/reject.sidecar" ]; then
    cmp "$STATE/reject.sidecar" /etc/config/usteer.apk-new
  else
    [ ! -e /etc/config/usteer.apk-new ]
  fi
  [ "$(pidof usteerd)" = "$baseline_pid" ]
  cmp "/proc/$baseline_pid/exe" /sbin/usteerd
  ubus -t 3 call usteer get_config >"$STATE/reject.effective.current"
  cmp "$STATE/reject.effective" "$STATE/reject.effective.current"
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
  a add --simulate "$pkg" >"$STATE/$phase.plan" 2>&1 || { cat "$STATE/$phase.plan"; return 1; }
  cat "$STATE/$phase.plan"
  # No --no-scripts, no --no-commit-hooks, no manual init repair.
  checked_add /mnt/lab/trust "$pkg" >"$STATE/$phase.log" 2>&1 || { cat "$STATE/$phase.log"; return 1; }
  cat "$STATE/$phase.log"
  logread | tail -80 || :
}
# Only synthetic UCI on isolated no-NIC guest.
expect_config() {
  local key="$1" pattern="$2" value
  value="$(jsonfilter -i "$STATE/current.json" -e "@.$key")"
  printf 'PROFILE %s=%s\n' "$key" "$value"
  printf '%s\n' "$value" | grep -Ex "$pattern" >/dev/null || {
    echo "FAIL profile key=$key expected=$pattern"; exit 1;
  }
}
passive_assert() {
  health
  expect_config local_mode 'true|1'
  expect_config suppress_btm_query_replies 'true|1'
  for key in assoc_steering probe_steering load_kick_enabled target_measurement_enabled; do
    expect_config "$key" 'false|0'
  done
  for key in aggressiveness min_snr min_connect_snr initial_connect_delay band_steering_interval roam_scan_snr roam_trigger_snr link_measurement_interval load_balancing_threshold; do
    expect_config "$key" '0'
  done
  # get_config may omit empty owned callback fields. No nonempty override
  # or script is acceptable. Check the actual decoded JSON, not UCI alone.
  [ -z "$(jsonfilter -i "$STATE/current.json" -e '@.aggressiveness_mac_list[*]' 2>/dev/null || :)" ]
  [ -z "$(jsonfilter -i "$STATE/current.json" -e '@.node_up_script' 2>/dev/null || :)" ]
  a info -v | grep -Fx 'usteer-ng-0.2.0-r24'
  cmp "$STATE/candidate.world" /etc/apk/world
  a info -v | sort >"$STATE/passive.packages"
  cmp "$STATE/candidate.packages" "$STATE/passive.packages"
  echo 'RESULT EFFECTIVE_PASSIVE_PROFILE PASS'
}

verify
case "$1" in

native_verify)
  apk --version
  for pkg in "$OLD" "$NEW"; do
    name="$(basename "$pkg")"
    a verify "$pkg"
    echo "RESULT NATIVE_TRUSTED_$name PASS"
    reject "$name-wrong" /mnt/lab/wrong verify "$pkg"
    reject "$name-empty" /mnt/lab/empty verify "$pkg"
    reject "$name-original" /mnt/lab/empty verify "/mnt/lab/original/$name"
    reject "$name-truncated" /mnt/lab/trust verify "/mnt/lab/truncated/$name"
  done
  ;;
reject_install)
  # Raw wrong-key/empty/original add controls remain, each with immediate
  # state assertions. Raw truncated add already FAILED atomicity in CI #1.
  printf 'aarch64_cortex-a53\naarch64_generic\nall\n' >/etc/apk/arch
  a info -v | sort >"$STATE/reject.before.packages"
  cp -p /etc/apk/world "$STATE/reject.before.world"
  assert_uninstalled
  reject install-wrong /mnt/lab/wrong add "$OLD"
  assert_uninstalled
  reject install-empty /mnt/lab/empty add "$OLD"
  assert_uninstalled
  reject install-original /mnt/lab/empty add "/mnt/lab/original/$(basename "$OLD")"
  assert_uninstalled
  echo 'RESULT RAW_UNTRUSTED_INSTALL_NO_MUTATION PASS'
  reject_checked_add install-wrong /mnt/lab/wrong "$OLD"
  assert_uninstalled
  reject_checked_add install-empty /mnt/lab/empty "$OLD"
  assert_uninstalled
  reject_checked_add install-original /mnt/lab/empty "/mnt/lab/original/$(basename "$OLD")"
  assert_uninstalled
  reject_checked_add install-truncated /mnt/lab/trust "/mnt/lab/truncated/$(basename "$OLD")"
  assert_uninstalled
  echo 'RESULT PREFLIGHT_REJECT_INSTALL_NO_MUTATION PASS'
  ;;
reject_upgrade)
  health
  baseline_pid="$(pidof usteerd)"
  cp "$STATE/current.json" "$STATE/reject.effective"
  rm -f "$STATE/reject.sidecar"
  if [ -f /etc/config/usteer.apk-new ]; then
    cp -p /etc/config/usteer.apk-new "$STATE/reject.sidecar"
  fi
  assert_baseline_unchanged
  reject upgrade-wrong /mnt/lab/wrong add "$NEW"
  assert_baseline_unchanged
  reject upgrade-empty /mnt/lab/empty add "$NEW"
  assert_baseline_unchanged
  reject upgrade-original /mnt/lab/empty add "/mnt/lab/original/$(basename "$NEW")"
  assert_baseline_unchanged
  echo 'RESULT RAW_UNTRUSTED_UPGRADE_NO_MUTATION PASS'
  reject_checked_add upgrade-wrong /mnt/lab/wrong "$NEW"
  assert_baseline_unchanged
  reject_checked_add upgrade-empty /mnt/lab/empty "$NEW"
  assert_baseline_unchanged
  reject_checked_add upgrade-original /mnt/lab/empty "/mnt/lab/original/$(basename "$NEW")"
  assert_baseline_unchanged
  reject_checked_add upgrade-truncated /mnt/lab/trust "/mnt/lab/truncated/$(basename "$NEW")"
  assert_baseline_unchanged
  health
  [ "$(pidof usteerd)" = "$baseline_pid" ]
  echo 'RESULT PREFLIGHT_REJECT_UPGRADE_NO_MUTATION PASS'
  ;;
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

active_fixture)
  # Positive control: explicitly configure actions, no actual AP exists.
  uci set 'usteer.@usteer[0].local_mode=1'
  uci set 'usteer.@usteer[0].suppress_btm_query_replies=0'
  uci set 'usteer.@usteer[0].aggressiveness=4'
  uci set 'usteer.@usteer[0].link_measurement_interval=30000'
  uci set 'usteer.@usteer[0].band_steering_interval=1000'
  uci set 'usteer.@usteer[0].assoc_steering=1'
  uci set 'usteer.@usteer[0].probe_steering=1'
  uci set 'usteer.@usteer[0].load_kick_enabled=1'
  uci set 'usteer.@usteer[0].min_snr=-75'
  uci set 'usteer.@usteer[0].min_connect_snr=-70'
  uci set 'usteer.@usteer[0].roam_scan_snr=-65'
  uci set 'usteer.@usteer[0].roam_trigger_snr=-75'
  uci set 'usteer.@usteer[0].initial_connect_delay=100'
  uci set 'usteer.@usteer[0].load_balancing_threshold=5'
  uci add_list 'usteer.@usteer[0].aggressiveness_mac_list=02:00:00:00:00:01,4'
  uci commit usteer
  "$INIT" reload
  health
  expect_config aggressiveness '4'
  expect_config suppress_btm_query_replies 'false|0'
  expect_config link_measurement_interval '30000'
  expect_config band_steering_interval '1000'
  expect_config assoc_steering 'true|1'
  jsonfilter -i "$STATE/current.json" -e '@.aggressiveness_mac_list[*]' | grep -Fx '02:00:00:00:00:01,4'
  echo 'RESULT ACTIVE_PROFILE_POSITIVE_CONTROL PASS'
  ;;
passive_reload)
  health
  before_pid="$(pidof usteerd)"
  uci set 'usteer.@usteer[0].local_mode=1'
  uci set 'usteer.@usteer[0].suppress_btm_query_replies=1'
  for key in aggressiveness assoc_steering probe_steering load_kick_enabled target_measurement_enabled min_snr min_connect_snr initial_connect_delay band_steering_interval roam_scan_snr roam_trigger_snr link_measurement_interval load_balancing_threshold; do
    uci set "usteer.@usteer[0].$key=0"
  done
  uci -q delete 'usteer.@usteer[0].aggressiveness_mac_list'
  # Fixture starts with no script, not a test of clearing a live script.
  uci -q delete 'usteer.@usteer[0].node_up_script' || :
  uci commit usteer
  "$INIT" reload
  passive_assert
  [ "$(pidof usteerd)" = "$before_pid" ]
  cp -p /etc/config/usteer "$STATE/passive.config"
  cp "$STATE/current.json" "$STATE/passive.effective"
  echo 'RESULT PASSIVE_RELOAD_SAME_PID PASS'
  ;;
passive_restart)
  "$INIT" restart
  passive_assert
  cmp "$STATE/passive.config" /etc/config/usteer
  cmp "$STATE/passive.effective" "$STATE/current.json"
  rm -f /root/apk-guest-s95
  sync
  echo 'RESULT PASSIVE_MANAGED_RESTART PASS'
  ;;
passive_boot)
  settle
  passive_assert
  cmp "$STATE/passive.config" /etc/config/usteer
  cmp "$STATE/passive.effective" "$STATE/current.json"
  echo 'RESULT PASSIVE_MANAGED_BOOT PASS'
  ;;
restore_fixture)
  # Explicit restoration of synthetic baseline UCI before signed downgrade.
  cp -p "$STATE/baseline.config" /etc/config/usteer
  sync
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
*) exit 2;;
esac
echo "RESULT APK_GUEST_PHASE_$1 PASS"
