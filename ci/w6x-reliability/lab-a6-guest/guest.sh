#!/bin/sh
# QEMU-only coordinator. Source APK and injector are mounted read-only.
set -u
case "$1" in
install)
    printf '%s  %s\n' '3888e35fe39da151db6f45066afd9c1175163fb73fd798838cb1bf72aec8cd66' '/mnt/lab/usteer-ng-0.2.0-r24.apk' | sha256sum -c - || exit 1
    echo "GUEST_APK_PRIMARY_ARCH=$(apk --print-arch)"
    cat /etc/apk/arch
    # The original Filogic APK is aarch64_cortex-a53; the QEMU armsr guest
    # is aarch64_generic. Allow both for THIS transaction only. No repackaging,
    # signature change, persistent arch override or production modifications.
    # apk-tools selects candidate architecture from its first --arch;
    # keep the original generic packages as the compatible secondary ABI.
    apk --arch aarch64_cortex-a53 --arch aarch64_generic \
        --repositories-file /dev/null --no-network --no-cache \
        --allow-untrusted --force-non-repository -vv add \
        /mnt/lab/usteer-ng-0.2.0-r24.apk || exit 1
    [ -x /sbin/usteerd ] || exit 1
    echo 'RESULT R24_ORIGINAL_APK_INSTALLED PASS'
    ;;
mark)
    cp -p /etc/rc.local /tmp/a6-rc.local.original || exit 1
    grep -q 'touch /root/a6-s95-settled' /etc/rc.local || sed -i '/^exit 0/i touch /root/a6-s95-settled' /etc/rc.local || exit 1
    rm -f /root/a6-s95-settled
    echo 'RESULT S95_MARKER_ARMED PASS'
    ;;
settled)
    [ -f /root/a6-s95-settled ] || { echo 'RESULT S95_MARKER FAIL'; exit 1; }
    echo 'RESULT S95_MARKER PASS'
    ;;
baseline|smoke|direct|procd|rpc|restore)
    exec /bin/sh /mnt/lab/guest-probe.sh "$1"
    ;;
*) echo 'unknown phase' >&2; exit 2;;
esac
