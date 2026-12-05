# Reliability 0.1.0 — candidate 1

Development only; do not install with the baseline installer. SDK and feed pins unchanged; build archives exact HEAD. Defaults: aggression 1, periodic steering and scan opt-in. Partial updates preserve omitted fields; explicit empty arrays clear lists. Full reset frees owned lists, keeps existing interface/script omission semantics. Validate known field types, duplicates, arrays, aggression, local station update interval and MAC overrides before mutation. Unknown keys ignored. Native unit test covers actual MAC parser and scalar bounds. Further real libubox/ubus integration tests, timing audit, signing, and rollback from confirmed baseline required. No RCPI/RSNI or destination-selection changes yet.

## Candidate 2

Native configuration RPC comparison uses the exact libubox/ubus revisions from the SDK recipes and the original baseline source pin. Only the lab libubus default socket is changed to a disposable path. No radio backend; no live OpenWrt. CI archives request/response logs and assertions, requires integration success before the W6x cross-build. Explicit empty update is a no-op; duplicate field test uses binary RPC (not JSON). Package release bumped to r2 to distinguish it from the previous candidate. No assertion of wireless behavior or full security validation.

## Candidate 3 — first policy hardening pass

Signed RSSI margin, safe beacon counters and elapsed time, wider band cycle counter, no BTM with empty explicit candidates, cap band candidate count, no autonomous BTM on disabled/unknown nodes, no local forced kick at levels 0–3 or failed BTM RPC, pending kick blocks new requests, accepted-but-still-associated response uses rejection cooldown minimum. Preserve client-initiated query reply path. Tests cover arithmetic and prior config regressions. Still require policy/hostapd fixture tests, token correlation, timing validation and live evaluation. No destination measurement selection change.
