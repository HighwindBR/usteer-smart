#!/bin/sh
set -eu
T="$1"; LOCK="$T/lock"; BOOT_ID="$3"; CONFIRM_SECONDS=4
monotonic_now() { awk '{print int($1)}' /proc/uptime; }
. "$(dirname "$0")/../../tools/w6x/reliability-transaction.sh"
. "$(dirname "$0")/../../tools/w6x/reliability-controller.sh"
tx_install() { tx_state INSTALLING && tx_state WAIT_CONFIRM; }
tx_confirm() { tx_state CONFIRMED; }
tx_recover() { tx_state ROLLED_BACK; }
case "$2" in
    queue) ctl_queue;;
    tick) ctl_tick;;
    confirm) ctl_confirm_request;;
    rollback) ctl_rollback;;
    *) exit 2;;
esac
