#!/usr/bin/env bash
# CI ONLY: scratch-root APK smoke rehearsal; never target host or router DB.
# Synthetic old package + unrelated keeper; REAL candidate APK from CI.
# Force-broken-world is permitted ONLY in this incomplete disposable root.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# -eq 3 ]] || { echo "Usage: $0 SDK_APK CANDIDATE_APK EVIDENCE_DIR" >&2; exit 2; }
APK_BIN="$1"; CANDIDATE="$2"; OUT="$3"
[[ -x "$APK_BIN" && -f "$CANDIDATE" && -d "$OUT" ]] || exit 2
[[ "$(basename "$CANDIDATE")" == usteer-ng-0.2.0-r21.apk ]] || exit 2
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
# Every package operation uses ROOT created above: NEVER on active OS.
a() {
    "$APK_BIN" --root "$ROOT" --arch aarch64_cortex-a53 \
        --repositories-file /dev/null --no-network --no-cache \
        --allow-untrusted --force-non-repository "$@"
}
# Transaction-only flags: apk info does not accept commit/script options.
txn() { a add --no-scripts --no-commit-hooks "$@"; }
snap() { a info -v | awk '{print $1}' | sort > "$1"; }
txn --initdb --usermode "$BASELINE" "$KEEP" > "$OUT/sandbox-seed.log" 2>&1
snap "$OUT/sandbox-before.txt"
grep -Fx 'usteer-2025.10.04~1d6524c6-r1' "$OUT/sandbox-before.txt" >/dev/null
grep -Fx 'w6x-test-keeper-1-r1' "$OUT/sandbox-before.txt" >/dev/null
[[ "$(wc -l < "$OUT/sandbox-before.txt")" -eq 2 ]]
cp "$ROOT/etc/config/usteer" "$WORK/config.backup"
cp "$ROOT/etc/init.d/usteer" "$WORK/init.backup"
cp "$ROOT/etc/apk/world" "$WORK/world.backup"
cp "$ROOT/sbin/usteerd" "$WORK/binary.backup"
sha256sum "$ROOT/sbin/usteerd" > "$OUT/sandbox-before-binary.sha256"
# Missing real libraries: force-broken-world ONLY in the artificial root.
# This DOES NOT test actual W6x dependency resolution.
txn --simulate --force-broken-world "$CANDIDATE" '!usteer' > "$OUT/sandbox-install.plan" 2>&1
cat "$OUT/sandbox-install.plan"
grep -E 'Purging usteer |Installing usteer-ng ' "$OUT/sandbox-install.plan"
txn --force-broken-world "$CANDIDATE" '!usteer' > "$OUT/sandbox-install.log" 2>&1
snap "$OUT/sandbox-after-install.txt"
grep -Fx 'usteer-ng-0.2.0-r21' "$OUT/sandbox-after-install.txt" >/dev/null
grep -Fx 'w6x-test-keeper-1-r1' "$OUT/sandbox-after-install.txt" >/dev/null
[[ "$(wc -l < "$OUT/sandbox-after-install.txt")" -eq 2 ]]
[[ -s "$ROOT/sbin/usteerd" ]]
! cmp -s "$WORK/binary.backup" "$ROOT/sbin/usteerd"
txn --simulate --force-broken-world "$BASELINE" '!usteer-ng' > "$OUT/sandbox-rollback.plan" 2>&1
cat "$OUT/sandbox-rollback.plan"
grep -E 'Purging usteer-ng |Installing usteer ' "$OUT/sandbox-rollback.plan"
txn --force-broken-world "$BASELINE" '!usteer-ng' > "$OUT/sandbox-rollback.log" 2>&1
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
cat > "$OUT/sandbox-scope.txt" <<'EOF'
PASS: scratch-root APK package switching and restoration with synthetic baseline.
LIMITED: candidate is a real W6x ARM APK; previous package is synthetic.
LIMITED: --force-broken-world bypassed dependency closure ONLY in scratch root.
NOT TESTED: actual W6x package DB, keys, package scripts, hostapd, radio,
network, production UCI layout, service watchdog, physical rollback.
BLOCKED: no physical W6x deployment authorized.
EOF
cat "$OUT/sandbox-scope.txt"
