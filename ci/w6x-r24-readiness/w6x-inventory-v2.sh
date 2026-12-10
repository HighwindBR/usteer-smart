#!/bin/sh
# W6x r24 LAB: read-only, privacy-minimized hardware preflight.
# No writes, APK mutation, UCI dump, package DB export or network access.
# Execute on physical W6x ONLY with fresh explicit user approval.
set -u
LC_ALL=C
export LC_ALL

safe_field() {
    case "$1" in
        ''|*[!A-Za-z0-9._/-]*) printf 'UNAVAILABLE' ;;
        *) printf '%s' "$1" ;;
    esac
}
safe_hash() {
    if [ -f "$1" ] && [ ! -L "$1" ] &&
       command -v sha256sum >/dev/null 2>&1; then
        value="$(sha256sum "$1" 2>/dev/null | awk 'NR==1 {print $1}')"
        case "$value" in
            *[!0123456789abcdef]*|'') echo UNAVAILABLE ;;
            *) [ "$(printf '%s' "$value" | wc -c | tr -d ' ')" -eq 64 ] &&
               echo "$value" || echo UNAVAILABLE ;;
        esac
    else
        echo UNAVAILABLE
    fi
}
echo 'W6X_R24_READONLY_INVENTORY_V2'
echo 'installation_authorized=false'
echo 'collection_mode=readonly'
echo 'soname_observation_scope=path_presence_only'

for key in DISTRIB_ID DISTRIB_RELEASE DISTRIB_REVISION DISTRIB_TARGET DISTRIB_ARCH; do
    value=UNAVAILABLE
    if [ -r /etc/openwrt_release ]; then
        candidate="$(sed -n "s/^$key=//p" /etc/openwrt_release 2>/dev/null |
                     head -n 1 | tr -d "'\"")"
        value="$(safe_field "$candidate")"
    fi
    printf '%s=%s\n' "$key" "$value"
done
printf 'uname_machine=%s\n' "$(safe_field "$(uname -m 2>/dev/null)")"
printf 'uname_kernel=%s\n' "$(safe_field "$(uname -r 2>/dev/null)")"

if [ -r /etc/apk/arch ]; then
    printf 'apk_primary_arch=%s\n' "$(safe_field "$(head -n 1 /etc/apk/arch 2>/dev/null)")"
else
    echo 'apk_primary_arch=UNAVAILABLE'
fi
if command -v apk >/dev/null 2>&1; then
    echo 'apk_present=true'
    # Export only relevant package/version labels; never the full APK DB.
    apk info -v 2>/dev/null | awk '
        /^(usteer-ng|usteer|luci-app-usteer|libblobmsg-json[0-9]*|libubox[0-9]*|libubus[0-9]*|libjson-c[0-9]*|libnl-tiny[0-9]*|libgcc[0-9]*|libc|hostapd[^-]*|wpad[^-]*)(-|$)/ &&
        /^[A-Za-z0-9_.+~:-]+$/ && length($0)<=160 {print "pkg=" $0}
    '
else
    echo 'apk_present=false'
fi

if [ -r /etc/apk/world ]; then
    echo 'apk_world_targeted_readable=true'
    printf 'apk_world_sha256=%s\n' "$(safe_hash /etc/apk/world)"
    # Exact usteer/LuCI constraints only, not arbitrary private world names.
    awk '
        # APKv3 local-file package identity pin: name><Q1<20-byte-base64>.
        # Accept "/" and "+" only inside the strictly sized identity digest.
        /^(usteer-ng|usteer|luci-app-usteer)><Q1/ {
            prefix = $0
            sub(/><Q1.*/, "", prefix)
            hash = substr($0, length(prefix) + length("><Q1") + 1)
            if (length(hash) == 28 && hash ~ /^[A-Za-z0-9+\/]+=$/ &&
                length($0) <= 160)
                print "world_target=" $0
            next
        }
        # Standard version/tag/exclusion constraints only. Do not expose
        # unrelated package names or entire APK world contents.
        /^!?(usteer-ng|usteer|luci-app-usteer)([=<>~@]|$)/ &&
        /^[A-Za-z0-9_.+~:<>=!@-]+$/ && length($0)<=160 {
            print "world_target=" $0
        }
    ' /etc/apk/world
else
    echo 'apk_world_targeted_readable=false'
    echo 'apk_world_sha256=UNAVAILABLE'
fi

for name in libblobmsg_json.so.20260213 libc.so libgcc_s.so.1 \
            libjson-c.so.5 libnl-tiny.so.1 libubox.so.20260213 \
            libubus.so.20251202; do
    present=absent
    for dir in /lib /usr/lib; do
        if [ -e "$dir/$name" ]; then present=present; break; fi
    done
    printf 'soname=%s:%s\n' "$name" "$present"
done

if [ -f /sbin/usteerd ]; then
    echo 'usteerd_binary_present=true'
else
    echo 'usteerd_binary_present=false'
fi
printf 'usteerd_sha256=%s\n' "$(safe_hash /sbin/usteerd)"
printf 'usteer_config_sha256=%s\n' "$(safe_hash /etc/config/usteer)"
printf 'wireless_config_sha256=%s\n' "$(safe_hash /etc/config/wireless)"
printf 'usteer_init_sha256=%s\n' "$(safe_hash /etc/init.d/usteer)"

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
value="$(df -k /overlay 2>/dev/null | awk 'NR==2 {print $4}')"
case "$value" in ''|*[!0-9]*) value=UNAVAILABLE ;; esac
printf 'overlay_available_kib=%s\n' "$value"
value="$(awk '$1=="MemAvailable:" {print $2}' /proc/meminfo 2>/dev/null)"
case "$value" in ''|*[!0-9]*) value=UNAVAILABLE ;; esac
printf 'mem_available_kib=%s\n' "$value"
echo 'END_W6X_R24_READONLY_INVENTORY_V2'
