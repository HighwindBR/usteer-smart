#!/bin/sh
# W6x r24 LAB: genuine APK hook-enabled transaction, disposable root only.
# Never access physical W6x; use exact pinned OpenWrt helper and fake init.
set -eu
[ "$#" = 5 ] || exit 2
APK="$1"; OLD="$2"; NEW="$3"; OUT="$4"; FUNCTIONS="$5"
[ -f "$FUNCTIONS" ] && [ ! -L "$FUNCTIONS" ] || exit 2
[ "$(id -u)" != 0 ] || exit 2
[ ! -e /lib/functions.sh ] || { echo "BLOCKED: unexpected live OpenWrt functions on runner"; exit 2; }
[ ! -e /etc/init.d/usteer ] || { echo "BLOCKED: unexpected live usteer init on runner"; exit 2; }
W="$(mktemp -d)"
trap 'rm -rf "$W"' EXIT
R="$W/root"; mkdir -p "$R/etc/apk" "$R/lib" "$W/luci/etc"
cp "$FUNCTIONS" "$R/lib/functions.sh"
export LAB_ACTION_FILE="$OUT/apk-hook-actions.txt"
export LAB_ROOT="$R"
: > "$LAB_ACTION_FILE"
cat > "$R/etc/rc.common" <<'SH'
#!/bin/sh
[ "$1" = "$LAB_ROOT/etc/init.d/usteer" ] || exit 71
case "$2" in enable|disable) ;; *) exit 72 ;; esac
printf '%s\n' "$2" >> "$LAB_ACTION_FILE"
SH
chmod 755 "$R/etc/rc.common"
# The real /etc/init.d/usteer from the APK is never executed in this
# nonempty IPKG_INSTROOT branch. Fake rc.common only logs requests.
echo aarch64_cortex-a53 > "$R/etc/apk/arch"
: > "$R/etc/apk/repositories"
echo synthetic-luci > "$W/luci/etc/luci-marker"
a() { "$APK" --root "$R" --arch aarch64_cortex-a53 --repositories-file /dev/null --no-network --no-cache --allow-untrusted --force-non-repository "$@"; }
add() { a add --no-commit-hooks "$@"; }
packages=""
for name in libblobmsg-json20260213 libc libjson-c5 libnl-tiny1 libubox20260213 libubus20251202; do
  mkdir -p "$W/$name/etc"
  echo stub > "$W/$name/etc/$name"
  "$APK" mkpkg --info "name:$name" --info version:1-r1 --info arch:aarch64_cortex-a53 --info license:MIT --files "$W/$name" --output "$W/$name.apk"
  packages="$packages $W/$name.apk"
done
"$APK" mkpkg --info name:luci-app-usteer --info version:26.337.61283~71822e3 --info arch:aarch64_cortex-a53 --info license:MIT --info depends:usteer --files "$W/luci" --output "$W/luci.apk"
# Intentional splitting: each package path was generated inside private mktemp.
add --initdb --usermode $packages "$OLD" "$W/luci.apk" > "$OUT/rc218-seed.log" 2>&1
[ -s "$LAB_ACTION_FILE" ] || { echo "FAIL: no APK init event on scratch baseline install"; exit 1; }
cp "$LAB_ACTION_FILE" "$OUT/apk-actions-after-seed.txt"
# The hash of the INSTALLED APK payload, not an intermediate .pkgdir ELF,
# is the correct comparison against the read-only device binary evidence.
sha256sum "$R/sbin/usteerd" > "$OUT/rc218-installed-old-elf.sha256"
printf '%s  %s\n' \
  '9cae5d8dcc9e06f5330732c78a73f077363386c8852fcd8a4db70919705561ec' \
  "$R/sbin/usteerd" | sha256sum -c -
echo 'PASS: reference APK installed ELF matches observed W6x binary'
a info -v | sort > "$OUT/rc218-before.txt"
grep -Eq '^usteer-ng><' "$R/etc/apk/world"
grep -qx usteer "$R/etc/apk/world" || echo usteer >> "$R/etc/apk/world"
# REAL W6x has bare luci-app-usteer, NOT the synthetic hash pin
# produced by file-installed apk mkpkg. Rewrite ONLY the DISPOSABLE
# /tmp scratch world; preserve old usteer-ng content pin exactly.
awk '
  /^luci-app-usteer><Q1/ { print "luci-app-usteer"; next }
  { print }
' "$R/etc/apk/world" > "$W/world-bare-luci"
mv "$W/world-bare-luci" "$R/etc/apk/world"
grep -qx 'luci-app-usteer' "$R/etc/apk/world"
grep -Fxq 'usteer-ng><Q1xh62uZ8hXIGYZbWn7oKbmY1tU7M=' "$R/etc/apk/world"
grep -qx 'usteer' "$R/etc/apk/world"
if grep -Eq '^luci-app-usteer><' "$R/etc/apk/world"; then
  echo 'FAIL: synthetic LuCI remained pinned despite real-world modeling'
  exit 1
fi
cp "$R/etc/apk/world" "$W/world"
cp "$W/world" "$OUT/rc218-world-before.txt"
cp "$R/sbin/usteerd" "$W/usteerd"
cp "$R/etc/config/usteer" "$W/config"
if add --simulate "$NEW" > "$OUT/rc218-upgrade.plan" 2>&1; then
  echo 'PASS: same-name upgrade simulation accepted'
else
  echo 'BLOCKED: identity constraint refused upgrade'
  echo 'upgrade=REFUSED' > "$OUT/rc218-result.txt"
  exit 0
fi
if grep -E '^\([0-9]+/[0-9]+\)' "$OUT/rc218-upgrade.plan" | grep -Ev 'usteer-ng '; then
  echo 'FAIL: unrelated upgrade action'; exit 1
fi
add "$NEW" > "$OUT/rc218-upgrade.log" 2>&1
cp "$LAB_ACTION_FILE" "$OUT/apk-actions-after-upgrade.txt"
[ "$(wc -l < "$OUT/apk-actions-after-upgrade.txt")" -gt "$(wc -l < "$OUT/apk-actions-after-seed.txt")" ] || {
  echo "FAIL: no APK init event on upgrade"; exit 1;
}
a info -v | sort > "$OUT/rc218-upgraded.txt"
cp "$R/etc/apk/world" "$OUT/rc218-world-after-upgrade.txt"
grep -qx 'usteer-ng-0.2.0-r24' "$OUT/rc218-upgraded.txt"
if add --simulate "$OLD" > "$OUT/rc218-downgrade.plan" 2>&1; then
  add "$OLD" > "$OUT/rc218-downgrade.log" 2>&1
  cp "$LAB_ACTION_FILE" "$OUT/apk-actions-after-downgrade.txt"
  [ "$(wc -l < "$OUT/apk-actions-after-downgrade.txt")" -gt "$(wc -l < "$OUT/apk-actions-after-upgrade.txt")" ] || {
    echo "FAIL: no APK init event on downgrade"; exit 1;
  }
else
  echo 'BLOCKED: downgrade refused'
  echo 'downgrade=REFUSED' > "$OUT/rc218-result.txt"
  exit 0
fi
a info -v | sort > "$OUT/rc218-restored.txt"
cp "$R/etc/apk/world" "$OUT/rc218-world-after-downgrade.txt"
cmp "$OUT/rc218-before.txt" "$OUT/rc218-restored.txt"
cmp "$W/usteerd" "$R/sbin/usteerd"
cmp "$W/config" "$R/etc/config/usteer"
if cmp -s "$W/world" "$R/etc/apk/world"; then
  echo 'PASS: exact world bytes restored after same-name downgrade'
else
  diff -u "$W/world" "$R/etc/apk/world" > "$OUT/rc218-world-diff.txt" || :
  sort "$W/world" > "$W/world.sorted"
  sort "$R/etc/apk/world" > "$W/world.current.sorted"
  if cmp -s "$W/world.sorted" "$W/world.current.sorted"; then
    echo 'NOTICE: apk rewrote world ordering; constraint SET unchanged'
    cp "$W/world" "$R/etc/apk/world"
    cmp "$W/world" "$R/etc/apk/world"
    echo 'PASS: scratch world restored byte-for-byte from saved original'
  else
    echo 'BLOCKED: world constraint set changed during same-name migration'
    echo 'world_constraints=DIVERGED' > "$OUT/rc218-result.txt"
    exit 0
  fi
fi
echo 'upgrade_downgrade=PASS' > "$OUT/rc218-result.txt"
grep -qx 'luci-app-usteer' "$R/etc/apk/world"
grep -Fxq 'usteer-ng><Q1xh62uZ8hXIGYZbWn7oKbmY1tU7M=' "$R/etc/apk/world"
echo 'PASS: scripted APK upgrade/downgrade completed in scratch'
for file in "$OUT"/apk-actions-after-*.txt; do
  grep -Eq '^(enable|disable)
 "$file" || { echo "FAIL: missing fake init events"; exit 1; }
  if grep -Ev '^(enable|disable)
 "$file"; then echo 'FAIL: unexpected init command'; exit 1; fi
done
echo 'BLOCKED: script-enabled scratch is not live service/hostapd or physical rollback proof'
