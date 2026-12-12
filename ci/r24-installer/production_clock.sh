#!/bin/sh
# Preparation-only clock helpers. Caller sets LC_ALL=C, holds the transaction lock,
# and rejects any failed observation. Do not log raw boot identity.
# Centiseconds. Strict format, bounded for exact integer awk arithmetic.
clock_cs() {
    awk 'NR == 1 && $1 ~ /^[0-9]+\.[0-9][0-9]$/ && length($1) <= 12 { split($1,a,"."); printf "%.0f\n", a[1]*100+a[2]; ok=1 } END { if (!ok) exit 1 }' /proc/uptime
}
boot_id() {
    IFS= read -r b < /proc/sys/kernel/random/boot_id || return 1
    printf '%s\n' "$b" | awk 'length($0)==36 && $0 ~ /^[0-9a-f-]+$/ && substr($0,9,1)=="-" && substr($0,14,1)=="-" && substr($0,19,1)=="-" && substr($0,24,1)=="-" { x=$0; gsub(/-/,"",x); if(length(x)==32 && x ~ /^[0-9a-f]+$/ && x !~ /^0+$/){print;ok=1} } END {if(!ok)exit 1}'
}
