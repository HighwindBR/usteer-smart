#!/bin/sh
# Lab-only wrapper for original r24 /sbin/usteerd; never installed on W6x.
printf 'WRAPPER pid=%s mode=%s\n' "$$" "$1" >>/tmp/a6-wrapper.log
if [ "$1" = "-C" ]; then
    exec /sbin/usteerd "$@" 2>>/tmp/a6-daemon.stderr
fi
if [ -f /tmp/a6-use-libc ]; then
    export LD_PRELOAD=/mnt/lab/a6_guest_inject_libc.so
else
    export LD_PRELOAD=/mnt/lab/a6_guest_inject.so
fi
exec /sbin/usteerd "$@" >>/tmp/a6-daemon.stdout 2>>/tmp/a6-daemon.stderr
