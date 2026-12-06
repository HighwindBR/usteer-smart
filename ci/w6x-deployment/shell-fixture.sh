#!/bin/sh
# Lab-only launcher, never executes router services or touches live paths.
set -eu
umask 077
export LC_ALL=C
[ "$#" -eq 5 ] || exit 2
R="$(cd "$1" && pwd -P)"
T="$(cd "$2" && pwd -P)"
APK="$(realpath "$3")"
action="$4"
fault="$5"
case "$R" in */.deployment-work/root-shell-*) ;; *) exit 2;; esac
case "$T" in */.deployment-work/tx-shell-*) ;; *) exit 2;; esac
[ -d "$R/etc/apk/keys" ] && [ -f "$R/etc/apk/world" ] || exit 2
apk_read() { "$APK" --root "$R" --keys-dir etc/apk/keys --arch aarch64_cortex-a53 --no-network --no-cache "$@"; }
apk_change() { apk_read --force-non-repository add --no-scripts --no-commit-hooks "$@"; }
verify_package() { "$APK" --keys-dir "$R/etc/apk/keys" verify "$1"; }
service_stop() { echo SERVICE_STOP; }
service_start() { echo SERVICE_START; }
service_restore_enabled() { echo SERVICE_RESTORE_ENABLED; }
service_health() { echo "HEALTH $1"; [ "$fault" != health ]; }
checkpoint() { if [ "$fault" = "$1" ]; then kill -KILL "$$"; fi; }
. "$(dirname "$0")/../../tools/w6x/reliability-transaction.sh"
case "$action" in
    prepare) tx_prepare ;;
    install) tx_install ;;
    confirm) tx_confirm ;;
    recover) tx_recover auto ;;
    rollback) tx_recover manual ;;
    *) exit 2;;
esac
