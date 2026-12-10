#!/bin/sh /etc/rc.common
# Disposable guest only.
START=99
USE_PROCD=1
start_service() {
    [ -f /root/r24-native-installer-lab/active/journal ] || return 0
    procd_open_instance
    procd_set_param command /bin/sh /root/r24-native-installer-lab/native-worker.sh
    procd_close_instance
}
