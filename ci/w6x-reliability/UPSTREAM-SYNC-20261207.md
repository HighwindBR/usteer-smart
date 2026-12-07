# Upstream synchronization: experimental staging, 2026-12-07

- Baseline: W6x Smart Telemetry RC2.18.2, commit dfa4cf3da0e15802fc427e53874210bdbadadabc.
- Upstream: \`development\`, commit 3d31bb1d6c33961b8a3a08f06beb90750cbf8aed.
- Merge base: 081a655bbcb97964481c593eb461ece6e7823e1e.
- Scope: eight new upstream commits (7 code changes, 1 README edit).
- Experiment: \`w6x/upstream-sync-20261207\`; **do not deploy**.

## Conflict resolution

1. \`local_node.c\`: upstream relocates the SSID node-enable helper and refreshes SSID from hostapd. Carry forward RC2 telemetry-context invalidation, pending BSS-TM cancellation and parser hardening; never leave duplicate functions.
2. \`policy.c\`: upstream gives a viable higher band an explicit selection reason, implements RRM beacon request pacing and active/table fallback. Carry forward RC2 NO_SIGNAL and integer-overflow guards, and association-epoch checks around scan initiation. Upstream band preference can change behavior; requires radio-isolated testing before any W6x installation.
3. \`ubus.c\`: upstream adds node channel/op_class, probe_steering and a beacon-request RPC used by the new scheduler. Instrument the new beacon RPC with telemetry correlation only while the BSS object id remains known; preserve target measurement API, without duplicate obsolete scan helpers.
4. \`usteer.h\`: retain new RRM interval and beacon-request model alongside RC2 telemetry and target-measurement fields.
5. Remaining changes (6 GHz, remote state, STA cleanup, defaults, init/config, README) are non-overlapping file merges.

## Validation gates

- Native CI with ubus, address/undefined sanitizers and OTA/ELF package checks.
- Same-name original \`usteer-ng 0.0.1-r1\` -> candidate \`0.2.0-r21\` APK sandbox rehearsal.
- Source-level merge guards are **additional checks only**; they do not establish runtime correctness.
- Cross-check 802.11k/v hostapd RRM flows, queue lifetime and scan-induced association changes before deployment.
- No installation or mutation of the user's Acer Predator W6x is authorized by this staging branch.

### CI #44 fix: preserve Beacon report source identity

First staging CI failed compiling `local_node.c` (`ln` undeclared): upstream removed the explicit local-node argument from the Beacon report handler, but RC2 telemetry uses that origin for correct correlation. Keep `ln` as a handler argument and pass it from the hostapd ubus subscriber; retain upstream report parsing and channel-filtering logic. Add a regression guard. This is a laboratory conflict fix, not evidence of on-device functionality.

### CI #45 fix: update real-RPC regression to the upstream Beacon API

The daemon compiled after restoring the origin-node parameter. The native `tests/request_rpc.c` fixture still linked the removed `usteer_ubus_trigger_client_scan` function, causing a linker error. Adapt the fixture to instantiate the upstream `usteer_beacon_request`, register a realistic local node with the expected `obj_id`, invoke `usteer_ubus_beacon_request` and preserve the assertions for two beacon operating classes, returned RPC errors, source BSSID, request telemetry, and later targeted measurements. Do not re-add the obsolete production helper solely to satisfy a test.
