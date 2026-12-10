#!/bin/sh
# Shared decision primitive, isolated guest lab only.
# One pending file, same filesystem, distinct destination file names.
# The rename (not a preceding test) is the exclusive ownership decision.
claim_pending() {
    local state="$1" target="$2"
    case "$target" in confirmed.marker|recovering.marker) ;; *) return 2;; esac
    [ -f "$state/pending" ] || return 1
    [ ! -e "$state/confirmed.marker" ] || return 1
    [ ! -e "$state/recovering.marker" ] || return 1
    [ ! -e "$state/recovered.marker" ] || return 1
    mv "$state/pending" "$state/$target" 2>/dev/null || return 1
    return 0
}
