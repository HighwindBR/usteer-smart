#!/bin/sh
# Marker-only concurrency tests: no package or service operations.
set -eu
[ "$(uname -m)" = aarch64 ]
tr '\000' ' ' </proc/device-tree/model | grep -qi virt
[ -f /mnt/lab/APK_GUEST_LAB_ONLY ]
. /mnt/lab/claim.sh
R="$(mktemp -d /root/claim-lab.XXXXXX)"
trap 'rm -rf "$R"' EXIT
i=0; confirm_count=0; recover_count=0
while [ "$i" -lt 34 ]; do
    D="$R/case-$i"; mkdir "$D"
    printf '%s\n' "transaction-$i" >"$D/pending"
    # Two deterministic order controls followed by 32 concurrent attempts.
    if [ "$i" -eq 0 ]; then
        claim_pending "$D" confirmed.marker
        if claim_pending "$D" recovering.marker; then exit 1; fi
        printf 'confirm\n' >"$D/winner-c"
    elif [ "$i" -eq 1 ]; then
        claim_pending "$D" recovering.marker
        if claim_pending "$D" confirmed.marker; then exit 1; fi
        printf 'recover\n' >"$D/winner-r"
    else
        (
          touch "$D/ready-c"
          n=0; while [ ! -f "$D/go" ]; do n=$((n+1)); [ "$n" -lt 15 ]; sleep 1; done
          if claim_pending "$D" confirmed.marker; then echo confirm >"$D/winner-c"; fi
        ) & a=$!
        (
          touch "$D/ready-r"
          n=0; while [ ! -f "$D/go" ]; do n=$((n+1)); [ "$n" -lt 15 ]; sleep 1; done
          if claim_pending "$D" recovering.marker; then echo recover >"$D/winner-r"; fi
        ) & b=$!
        n=0
        until [ -f "$D/ready-c" ] && [ -f "$D/ready-r" ]; do
          n=$((n+1)); [ "$n" -lt 15 ] || { echo "FAIL barrier case=$i"; exit 1; }; sleep 1
        done
        touch "$D/go"
        wait "$a" || { echo "FAIL confirm worker case=$i"; exit 1; }
        wait "$b" || { echo "FAIL rollback worker case=$i"; exit 1; }
    fi
    [ ! -e "$D/pending" ]
    if [ -f "$D/confirmed.marker" ]; then
        [ -f "$D/winner-c" ]
        [ ! -e "$D/winner-r" ]
        [ ! -e "$D/recovering.marker" ]
        grep -Fx "transaction-$i" "$D/confirmed.marker"
        confirm_count=$((confirm_count+1))
    else
        [ -f "$D/recovering.marker" ]
        [ -f "$D/winner-r" ]
        [ ! -e "$D/winner-c" ]
        grep -Fx "transaction-$i" "$D/recovering.marker"
        recover_count=$((recover_count+1))
    fi
    if claim_pending "$D" confirmed.marker || claim_pending "$D" recovering.marker; then exit 1; fi
    echo "RESULT EXCLUSIVE_CLAIM_CASE_$i PASS"
    i=$((i+1))
done
[ "$((confirm_count+recover_count))" -eq 34 ]
[ "$confirm_count" -ge 1 ] && [ "$recover_count" -ge 1 ]
echo "RESULT EXCLUSIVE_CLAIM_MATRIX PASS cases=34 confirm=$confirm_count rollback=$recover_count"
