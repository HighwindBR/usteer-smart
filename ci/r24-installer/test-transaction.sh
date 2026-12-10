#!/bin/sh
set -eu
. "$(dirname "$0")/transaction.sh"
root=$(mktemp -d)
trap 'rm -rf "$root"' 0
# Deterministic clock fixture, not actual boot or elapsed time evidence.
journal_boot() { cat "$root/boot"; }
journal_now() { cat "$root/now"; }
echo boot-a >"$root/boot"
echo 100 >"$root/now"
new() { mkdir "$root/$1"; d="$root/$1"; }
doit() { journal_transition "$d" "$@" >/dev/null; }
expect() { [ "$(cut -d' ' -f1 "$d/journal")" = "$1" ]; }
reject() { if doit "$@"; then echo "unexpected acceptance: $*"; exit 1; fi; }
ready() { doit stage; doit arm 60; doit begin_upgrade; doit upgrade_done; expect CANDIDATE_READY; }

new success
reject begin_upgrade
doit stage
reject stage
reject arm 0
reject arm 99999
doit arm 60
expect PENDING
reject confirm
doit begin_upgrade
reject begin_upgrade
reject confirm
doit upgrade_done
doit confirm
expect CONFIRMED
reject rollback
echo 'PASS ordered success and terminal confirmation'

new expired
ready
echo 160 >"$root/now"
reject confirm
doit reconcile
expect RECOVERING
reject confirm
doit begin_recovery
reject begin_recovery
doit recovery_apk_done
doit recovered
expect RECOVERED
reject rollback
echo 'PASS deadline and verified recovery checkpoints'

echo 100 >"$root/now"
new uncertain
doit stage; doit arm 60; doit begin_upgrade
doit reconcile
expect NEEDS_LOCAL_RECOVERY
reject begin_upgrade
reject rollback
reject confirm
echo 'PASS uncertain upgrade refuses retry'

new recovery_uncertain
ready; doit rollback; doit begin_recovery
doit reconcile
expect NEEDS_LOCAL_RECOVERY
reject begin_recovery
reject recovered
echo 'PASS uncertain recovery refuses retry'

new reboot
ready
echo boot-b >"$root/boot"
reject confirm
doit reconcile
expect RECOVERING
echo boot-c >"$root/boot"
doit begin_recovery
doit recovery_apk_done
echo boot-d >"$root/boot"
doit recovered
expect RECOVERED
echo 'PASS reboot before and after recovery APK checkpoint'

new pending_reboot
doit stage; doit arm 60
echo boot-e >"$root/boot"
reject begin_upgrade
doit reconcile
expect NEEDS_LOCAL_RECOVERY
echo 'PASS pending reboot refuses blind upgrade'

new lock
ready
mkdir "$d/.journal-lock"
reject confirm
reject rollback
expect CANDIDATE_READY
rmdir "$d/.journal-lock"
echo 'PASS existing lock refuses both writers'

new race
ready
(doit confirm) & a=$!
(doit rollback) & b=$!
ra=0; rb=0
wait "$a" || ra=$?
wait "$b" || rb=$?
[ "$(( (ra == 0) + (rb == 0) ))" -eq 1 ]
case "$(cut -d' ' -f1 "$d/journal")" in CONFIRMED|RECOVERING) ;; *) exit 1;; esac
echo 'PASS competing confirmation and recovery have one winner'

new persistence
ready
sync() { return 1; }
reject confirm
expect CANDIDATE_READY
[ -d "$d/.journal-lock" ]
[ -f "$d/.journal-next" ]
reject rollback
echo 'PASS persistence failure preserves lock and refuses subsequent transition'
unset -f sync
