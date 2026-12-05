#!/bin/sh
# Laboratory preflight only. No live package transaction is implemented.
set -eu
umask 077
export LC_ALL=C
die() { echo "ERROR: $*" >&2; exit 1; }
[ "$#" -eq 2 ] && [ "$1" = "--check" ] || die "Usage: sh $0 --check BACKUP_DIR"
[ "$(id -u)" = 0 ] || die "Run as root on OpenWrt"
B="$(cd "$2" && pwd -P)"
OLD=usteer-2025.10.04~1d6524c6-r1.apk
NEW=usteer-ng-0.0.1-r1.apk
OLDHASH=c0852a30f8caddb3bb787f3ce03537ecfa1c5f31e4e4e5adbe58f863efcd9254
NEWHASH=bfb4a9e64ae769dad1ca0ba934eacc128a860528294e4e5a1b472ea59131549c
OLD_ELF=deb5faa68eb60d924d575b44cdd4123a7b9ca5a7b5a95e3069ffe375ed86cc71
NEW_ELF=9cae5d8dcc9e06f5330732c78a73f077363386c8852fcd8a4db70919705561ec
hashcheck() { printf '%s  %s\n' "$1" "$2" | sha256sum -c -; }
echo '=== BACKUP AND LIVE STATE ==='
(cd "$B" && sha256sum -c SHA256SUMS)
hashcheck "$OLDHASH" "$B/$OLD"
hashcheck "$NEWHASH" "$B/$NEW"
hashcheck "$OLD_ELF" /sbin/usteerd
cmp -s "$B/usteer.config" /etc/config/usteer || die "Live UCI differs from backup"
cmp -s "$B/apk-world" /etc/apk/world || die "Live world differs from backup"
test -s /lib/apk/db/installed || die "Unsupported APK database layout"
test -r /etc/apk/world || die "Missing world"
 /etc/init.d/usteer status
T="$(mktemp -d /tmp/usteer-lab.XXXXXX)"
trap 'rm -rf "$T"' EXIT
trap 'exit 1' HUP INT TERM
R="$T/root"
mkdir -p "$R/lib/apk/db" "$R/lib/apk/packages" "$R/etc/apk" "$R/etc/config" "$R/etc/init.d" "$R/sbin" "$R/tmp"
# Copy regular DB files only; never create links back to the live filesystem.
for f in /lib/apk/db/*; do
    [ -f "$f" ] || continue
    [ ! -L "$f" ] || die "Unexpected symlink in APK database: $f"
    [ "$(basename "$f")" != lock ] || continue
    cp -p "$f" "$R/lib/apk/db/"
done
cp -p /etc/apk/world "$R/etc/apk/world"
if [ -f /etc/apk/arch ]; then cp -p /etc/apk/arch "$R/etc/apk/arch"; fi
: > "$R/etc/apk/repositories"
cp -p "$B/usteer.config" "$R/etc/config/usteer"
cp -p "$B/usteer.init" "$R/etc/init.d/usteer"
cp -p "$B/usteerd" "$R/sbin/usteerd"
for f in /lib/apk/packages/usteer.*; do
    [ -f "$f" ] || continue
    [ ! -L "$f" ] || die "Unexpected symlink in package metadata"
    cp -p "$f" "$R/lib/apk/packages/"
done
cp -p "$B/$OLD" "$B/$NEW" "$R/tmp/"
lab() { apk --root "$R" --no-network --no-cache "$@"; }
# Local APKs are deliberately offline; the temporary root has no package cache.
# This override is restricted to the disposable root, never the live system.
lab_add() { lab --allow-untrusted --force-non-repository add --no-scripts --no-commit-hooks "$@"; }
snapshot() { apk info -v > "$T/live.unsorted"; sort "$T/live.unsorted" > "$T/live.$1"; }
lab_snapshot() { lab info -v > "$T/lab.unsorted"; sort "$T/lab.unsorted" > "$T/lab.$1"; }
snapshot before
lab_snapshot before
cmp -s "$T/live.before" "$T/lab.before" || die "Cloned database does not match live packages"
echo '=== ISOLATED INSTALL SIMULATION ==='
lab_add --simulate "$R/tmp/$NEW" > "$T/install.plan" 2>&1 || { cat "$T/install.plan"; die "Simulation failed"; }
cat "$T/install.plan"
grep -Eq 'Purging usteer \(2025\.10\.04~1d6524c6-r1\)' "$T/install.plan" || die "Unexpected removal"
grep -Eq 'Installing usteer-ng \(0\.0\.1-r1\)' "$T/install.plan" || die "Unexpected installation"
[ "$(grep -Ec '^\([0-9]+/[0-9]+\)' "$T/install.plan")" -eq 2 ] || die "Unexpected additional package changes"
echo '=== ISOLATED INSTALL (NO SCRIPTS, NO NETWORK) ==='
lab_add "$R/tmp/$NEW"
hashcheck "$NEW_ELF" "$R/sbin/usteerd"
lab_snapshot installed
sed '/^usteer-2025\.10\.04~1d6524c6-r1$/d' "$T/lab.before" > "$T/expected.unsorted"
echo 'usteer-ng-0.0.1-r1' >> "$T/expected.unsorted"
sort "$T/expected.unsorted" > "$T/expected"
cmp -s "$T/expected" "$T/lab.installed" || { diff -u "$T/expected" "$T/lab.installed" || :; die "Unexpected package set"; }
echo '=== WORLD AFTER INSTALL (USTEER ONLY) ==='
grep -E '^!?usteer([<>=~@-]|$)' "$R/etc/apk/world" || :
echo '=== ISOLATED ROLLBACK SIMULATION ==='
lab_add --simulate "$R/tmp/$OLD" '!usteer-ng' > "$T/rollback.plan" 2>&1 || { cat "$T/rollback.plan"; die "Rollback simulation failed"; }
cat "$T/rollback.plan"
grep -Eq 'Purging usteer-ng \(0\.0\.1-r1\)' "$T/rollback.plan" || die "Unexpected rollback removal"
grep -Eq 'Installing usteer \(2025\.10\.04~1d6524c6-r1\)' "$T/rollback.plan" || die "Unexpected rollback installation"
[ "$(grep -Ec '^\([0-9]+/[0-9]+\)' "$T/rollback.plan")" -eq 2 ] || die "Unexpected rollback package changes"
echo '=== ISOLATED ROLLBACK ==='
lab_add "$R/tmp/$OLD" '!usteer-ng'
hashcheck "$OLD_ELF" "$R/sbin/usteerd"
cp -p "$B/usteer.config" "$R/etc/config/usteer"
cp -p "$B/apk-world" "$R/etc/apk/world"
lab_snapshot restored
cmp -s "$T/lab.before" "$T/lab.restored" || die "Original package set not restored"
cmp -s "$B/apk-world" "$R/etc/apk/world" || die "Original world not restored"
cmp -s "$B/usteer.config" "$R/etc/config/usteer" || die "Original UCI not restored"
echo '=== LIVE STATE AFTER LAB ==='
snapshot after
cmp -s "$T/live.before" "$T/live.after" || die "Live package list changed during test"
cmp -s "$B/apk-world" /etc/apk/world || die "Live world changed during test"
cmp -s "$B/usteer.config" /etc/config/usteer || die "Live UCI changed during test"
hashcheck "$OLD_ELF" /sbin/usteerd
/etc/init.d/usteer status
echo 'PASS: isolated package install and rollback; live service unchanged'
