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
grep -E 'Purging usteer \\(' "$OUT/sandbox-remove-old.plan" >/dev/null
[[ "$(grep -Ec '^\\([0-9]+/[0-9]+\\)' "$OUT/sandbox-remove-old.plan")" -eq 1 ]]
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
grep -Fx 'usteer-ng-0.2.0-r21' "$OUT/sandbox-after-install.txt" >/dev/null
grep -Fx 'w6x-test-keeper-1-r1' "$OUT/sandbox-after-install.txt" >/dev/null
for dep in "${DEPS[@]}"; do grep -Fx "$dep-1-r1" "$OUT/sandbox-after-install.txt" >/dev/null; done
[[ "$(wc -l < "$OUT/sandbox-after-install.txt")" -eq 8 ]]
[[ -s "$ROOT/sbin/usteerd" ]]
! cmp -s "$WORK/binary.backup" "$ROOT/sbin/usteerd"
txdel --simulate usteer-ng > "$OUT/sandbox-remove-new.plan" 2>&1
grep -E 'Purging usteer-ng \\(' "$OUT/sandbox-remove-new.plan" >/dev/null
[[ "$(grep -Ec '^\\([0-9]+/[0-9]+\\)' "$OUT/sandbox-remove-new.plan")" -eq 1 ]]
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
cat > "$OUT/sandbox-scope.txt" <<'EOF'
PASS: scratch-root two-phase APK package switching and restoration.
LIMITED: TWO SEPARATE remove/install operations, NOT atomic or crash-safe.
LIMITED: candidate is a real W6x ARM APK; previous package is synthetic.
LIMITED: the APK resolved six ABI-named dependencies using synthetic stubs;
         real target dependencies and library ABI remain UNVERIFIED.
NOT TESTED: actual W6x package DB, keys, package scripts, hostapd, radio,
network, production UCI layout, service watchdog, physical rollback.
BLOCKED: no physical W6x deployment authorized.
EOF
cat "$OUT/sandbox-scope.txt"
