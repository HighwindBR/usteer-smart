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
    # The OpenWrt apk v3 local-package solver did not accept repeated
    # --arch flags (CI #12/#13). Mark the Cortex-A53 native ARM64 package
    # architecture as primary in the *disposable guest database* only.
    # Keep its original aarch64_generic ABI compatible. No package changes.
    cp -p /etc/apk/arch /tmp/a6-apk-original-arch || exit 1
    printf 'aarch64_cortex-a53\naarch64_generic\nall\n' > /etc/apk/arch || exit 1
    printf 'GUEST_LAB_ONLY_ARCH_OVERLAY: '; cat /etc/apk/arch
    apk --repositories-file /dev/null --no-network --no-cache \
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
    n=0
    while [ "$n" -lt 150 ]; do
        if [ -f /root/a6-s95-settled ]; then
            echo "RESULT S95_MARKER PASS waited_seconds=$n"
            break
        fi
        sleep 1
        n=$((n + 1))
    done
    if [ ! -f /root/a6-s95-settled ]; then
        echo 'RESULT S95_MARKER FAIL'
        ls -l /etc/rc.d/S95done /etc/rc.local || :
        cat /etc/rc.local || :
        exit 1
    fi
    ;;
libc_prepare)
    exec /bin/sh /mnt/lab/libc-rpc.sh prepare
    ;;
rpc_libc)
    exec /bin/sh /mnt/lab/libc-rpc.sh rpc
    ;;
calloc_a_rpc)
    exec /bin/sh /mnt/lab/libc-rpc.sh calloc_a
    ;;
baseline|smoke|direct|procd|rpc|startup_oom|restore)
    exec /bin/sh /mnt/lab/guest-probe.sh "$1"
    ;;
*) echo 'unknown phase' >&2; exit 2;;
esac
