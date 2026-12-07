#!/bin/sh
# RC2.17 manual READ-ONLY inventory; never installs, modifies Wi-Fi or uploads.
# Privacy: no serial numbers, MACs, SSIDs, UCI values, WAN IPs or credentials.
set -u
LC_ALL=C
export LC_ALL
printf '%s\n' 'W6X_RC217_READONLY_INVENTORY_V1' 'installation_authorized=false'
for key in DISTRIB_ID DISTRIB_RELEASE DISTRIB_REVISION DISTRIB_TARGET DISTRIB_ARCH; do
    if [ -r /etc/openwrt_release ]; then
        value="$(sed -n "s/^$key=//p" /etc/openwrt_release 2>/dev/null |
            head -n 1 | tr -d "'\"")"
        case "$value" in *[!A-Za-z0-9._/-]*|'') value=UNAVAILABLE ;; esac
    else
        value=UNAVAILABLE
    fi
    printf '%s=%s\n' "$key" "$value"
done
printf 'uname_machine=%s\n' "$(uname -m 2>/dev/null || echo UNAVAILABLE)"
printf 'uname_kernel=%s\n' "$(uname -r 2>/dev/null || echo UNAVAILABLE)"
if command -v apk >/dev/null 2>&1; then
    echo 'apk_present=true'
    apk info -v 2>/dev/null |
        awk '/^(usteer-ng|usteer|libubox[0-9]*|libubus[0-9]*|libblobmsg-json[0-9]*|libjson-c[0-9]*|libnl-tiny[0-9]*|libgcc[0-9]*|libc|hostapd[^-]*|wpad[^-]*|luci-app-usteer)(-|$)/ {print "pkg=" $0}'
else
    echo 'apk_present=false'
fi
if [ -f /sbin/usteerd ]; then
    echo 'usteerd_binary_present=true'
    if command -v sha256sum >/dev/null 2>&1; then
        hash="$(sha256sum /sbin/usteerd 2>/dev/null | awk '{print $1}')"
        if [ -z "$hash" ]; then hash=UNAVAILABLE; fi
        printf 'usteerd_sha256=%s\n' "$hash"
    fi
else
    echo 'usteerd_binary_present=false'
fi
for file in /etc/config/usteer /etc/config/wireless /etc/init.d/usteer; do
    case "$file" in
        /etc/config/usteer) label=usteer_config ;;
        /etc/config/wireless) label=wireless_config ;;
        /etc/init.d/usteer) label=usteer_init ;;
    esac
    if [ -f "$file" ] && [ ! -L "$file" ] &&
        command -v sha256sum >/dev/null 2>&1; then
        hash="$(sha256sum "$file" 2>/dev/null | awk '{print $1}')"
        if [ -z "$hash" ]; then hash=UNAVAILABLE; fi
    else
        hash=UNAVAILABLE
    fi
    printf '%s_sha256=%s\n' "$label" "$hash"
done
if [ -x /etc/init.d/usteer ]; then
    if /etc/init.d/usteer enabled >/dev/null 2>&1; then
        echo 'usteer_service_enabled=true'
    else
        echo 'usteer_service_enabled=false_or_unknown'
    fi
else
    echo 'usteer_service_enabled=NO_INIT_SCRIPT'
fi
if command -v pidof >/dev/null 2>&1 && pidof usteerd >/dev/null 2>&1; then
    echo 'usteerd_process_running=true'
else
    echo 'usteerd_process_running=false_or_unknown'
fi
if command -v ubus >/dev/null 2>&1; then
    if ubus -S list usteer 2>/dev/null | grep -qx 'usteer'; then
        echo 'ubus_usteer_present=true'
    else
        echo 'ubus_usteer_present=false_or_unknown'
    fi
fi
if [ -d /overlay ]; then
    value="$(df -k /overlay 2>/dev/null | awk 'NR==2 {print $4}')"
    case "$value" in *[!0-9]*|'') value=UNAVAILABLE ;; esac
    printf 'overlay_available_kib=%s\n' "$value"
fi
if [ -r /proc/meminfo ]; then
    value="$(awk '$1=="MemAvailable:" {print $2}' /proc/meminfo)"
    case "$value" in *[!0-9]*|'') value=UNAVAILABLE ;; esac
    printf 'mem_available_kib=%s\n' "$value"
fi
echo 'END_W6X_RC217_INVENTORY'
