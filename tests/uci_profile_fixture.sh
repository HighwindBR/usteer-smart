#!/usr/bin/env bash
# Execute candidate init functions with fixture UCI/procd inputs and the real
# pinned libubox jshn serializer. No /etc changes or live router access.
. "$LAB_JSHN"
. "$LAB_INIT"
config_get() {
    # Option names are fixed by the init script; values are fixture env vars.
    local value
    eval "value=\${UCI_$3-}"
    export "$1=$value"
}
config_get_bool() {
    config_get "$1" "$2" "$3"
}
config_list_foreach() {
    case "$2" in
        ssid_list) "$3" "lab-ssid" ;;
        aggressiveness_mac_list|event_log_types) : ;;
    esac
}
uci() { printf '%s\n' lan; }
ifstatus() { printf '%s\n' '{"l3_device":"lab0"}'; }
config_load() { [ "$1" = usteer ]; }
config_foreach() { "$1" fixture; }
ubus() {
    if [ "$*" = "-t 10 wait_for usteer" ]; then
        return 0
    fi
    [ "$1" = call ] && [ "$2" = usteer ] && [ "$3" = set_config ] || return 1
    printf '%s\n' "$4"
}
ENABLED=1
load_config
