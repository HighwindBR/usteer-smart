#!/usr/bin/env bash
set -Eeuo pipefail
umask 077
repo="$(cd "$(dirname "$0")/../.." && pwd -P)"
work="$repo/.deployment-work"
out="$repo/w6x-deployment-output"
mkdir -p "$out"
# Only evidence is made readable to the non-root upload step.
touch "$out/deployment.log"
chmod 644 "$out/deployment.log"
exec > >(tee "$out/deployment.log") 2>&1
apk="$work/sdk/staging_dir/host/bin/apk"
test -x "$apk"
"$apk" --version
secret="$(mktemp -d)"
trap 'rm -rf "$secret"; chmod -R a+rX "$out"' EXIT
mkdir "$secret/keys" "$secret/wrong"
openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:2048 -out "$secret/private.pem" 2>/dev/null
openssl pkey -in "$secret/private.pem" -pubout -out "$secret/keys/test.pem"
openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:2048 -out "$secret/wrong-private.pem" 2>/dev/null
openssl pkey -in "$secret/wrong-private.pem" -pubout -out "$secret/wrong/test.pem"
for v in baseline candidate; do
    bash "$repo/ci/w6x-deployment/sign-local.sh" "$apk" "$secret/private.pem" \
        "$secret/keys/test.pem" "$work/$v.apk" "$work/$v-signed.apk"
    if "$apk" --keys-dir "$secret/wrong" verify "$work/$v-signed.apk"; then
        echo "ERROR: wrong key accepted" >&2; exit 1
    fi
    head -c 32 "$work/$v-signed.apk" > "$secret/truncated.apk"
    if "$apk" --keys-dir "$secret/keys" verify "$secret/truncated.apk"; then
        echo "ERROR: truncated APK accepted" >&2; exit 1
    fi
    mkdir "$work/$v-extracted"
    "$apk" --keys-dir "$secret/keys" extract --destination "$work/$v-extracted" "$work/$v-signed.apk"
done
printf '%s  %s\n' 9cae5d8dcc9e06f5330732c78a73f077363386c8852fcd8a4db70919705561ec "$work/baseline-extracted/sbin/usteerd" | sha256sum -c -
(cd "$work" && sha256sum baseline-extracted/sbin/usteerd candidate-extracted/sbin/usteerd) > "$out/elf.sha256"
echo 'PASS: both real APK signatures verified; wrong key and truncation rejected'
mkdir "$work/dependencies"
for name in libc libubox20260213 libubus20251202 libblobmsg-json20260213 libnl-tiny1 libjson-c5 luci-app-usteer; do
    dir="$secret/fixture-$name"
    mkdir -p "$dir/usr/share/usteer-lab"
    printf '%s\n' "$name" > "$dir/usr/share/usteer-lab/$name"
    set --
    if [ "$name" = luci-app-usteer ]; then set -- --info depends:usteer; fi
    "$apk" mkpkg --info "name:$name" --info version:1-r0 --info arch:aarch64_cortex-a53 \
        "$@" --files "$dir" --output "$secret/$name.apk"
    bash "$repo/ci/w6x-deployment/sign-local.sh" "$apk" "$secret/private.pem" \
        "$secret/keys/test.pem" "$secret/$name.apk" "$work/dependencies/$name.apk"
done
python3 "$repo/ci/w6x-deployment/transaction_lab.py" "$work" "$out" "$secret/keys/test.pem"
sh -n "$repo/tools/w6x/reliability-transaction.sh"
sh -n "$repo/ci/w6x-deployment/shell-fixture.sh"
python3 "$repo/ci/w6x-deployment/shell_lab.py" "$work" "$out" "$secret/keys/test.pem"
for f in reliability-controller.sh reliability-installer.sh usteer-reliability-recovery.init; do sh -n "$repo/tools/w6x/$f"; done
python3 "$repo/ci/w6x-deployment/controller_lab.py" "$work" "$out"
bash "$repo/ci/w6x-deployment/prepare-bundle.sh" "$apk" "$secret/private.pem" "$secret/keys/test.pem" "$work/baseline.zip" "$work/candidate.zip" "$work/bundle-test"
for v in baseline candidate; do
    cmp "$work/bundle-test/$v.elf" <(sha256sum "$work/$v-extracted/sbin/usteerd" | awk '{print $1}')
done
test "$(find "$work/bundle-test" -type f | wc -l)" -eq 6
(cd "$work/bundle-test" && sha256sum -c SHA256SUMS)
# Explicit root-relative keys-dir regression using a disposable APK database.
root="$work/root-shell-confirmed"
# Negative control: existing but empty keys directory inside cloned root.
mkdir "$root/etc/apk/no-trusted-keys"
if "$apk" --root "$root" --keys-dir etc/apk/no-trusted-keys --no-network --no-cache --arch aarch64_cortex-a53 --force-non-repository add --simulate --no-scripts --no-commit-hooks "$work/bundle-test/candidate.apk" > "$out/root-empty-keys.txt" 2>&1; then
    echo 'ERROR: APK accepted without matching trusted key' >&2; exit 1
fi
cat "$out/root-empty-keys.txt"
grep -F 'UNTRUSTED signature' "$out/root-empty-keys.txt"
"$apk" --root "$root" --keys-dir etc/apk/keys --no-network --no-cache --arch aarch64_cortex-a53 --force-non-repository add --simulate --no-scripts --no-commit-hooks "$work/bundle-test/candidate.apk" | tee "$out/root-keys-plan.txt"
grep -Fx '(1/1) Upgrading usteer-ng (0.0.1-r1 -> 0.1.0-r4)' "$out/root-keys-plan.txt"
echo 'PASS: signed local bundle and root-relative key directory'

# Separate, disposable device-compatibility artifact. Only explicit public
# files are exported; never upload the ephemeral private key or entire workdir.
device="$repo/w6x-device-signature-test"
mkdir -m 755 "$device"
for n in baseline.apk candidate.apk key.pem baseline.elf candidate.elf SHA256SUMS; do
    install -m 644 "$work/bundle-test/$n" "$device/$n"
done
printf '%s\n' 'LAB ONLY: disposable CI key; do not install on live root or add to global trusted keys.' > "$device/LAB-ONLY.txt"
chmod 644 "$device/LAB-ONLY.txt"
echo 'DEVICE LAB MANIFEST SHA256 (compare independently before testing):'
sha256sum "$device/SHA256SUMS"
echo 'PASS: disposable public device signature test bundle exported'
echo 'PASS: deployment laboratory (no real router or production keys used)'
