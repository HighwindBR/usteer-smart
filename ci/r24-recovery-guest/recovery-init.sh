#!/bin/sh /etc/rc.common
# QEMU lab only.
START=99
USE_PROCD=1
start_service() {
    [ -f /root/apk-guest-lab/pending ] || [ -f /root/apk-guest-lab/recovering.marker ] || return 0
    procd_open_instance
    procd_set_param command /bin/sh /root/apk-guest-lab/watchdog.sh
    procd_close_instance
}
