# Post-sync Beacon lifecycle regression — laboratory only

Base: `0a590d3915e52898300cd859a06f0a6140237be6`. CI #47 passed native integration and ARM SDK build, including same-name upgrade/downgrade in a disposable APK root. Deployment remains blocked.

Static review: paced Beacon requests are held per STA; disconnect invalidates request correlation and telemetry, but queue cleanup is called on full STA deletion. A queued entry stores a source object ID, not an association epoch. The new test seeds one pending request on a single local association and invokes the actual disconnect function. Expected desired contract: old queued request and timestamp are cleared. A failure establishes the queue-state mismatch in this narrow fixture, not a reproduced radio failure. This commit intentionally adds only the regression test (red-first); no production behavior changes.

Follow-up: test actual scheduler pacing, source-specific cancellation with multiple BSSs, same-BSS reassociation, SSID/context change, AP removal, active/table fallback, and candidate selection. Validate that stale requests never get associated with a new connection. Keep Smart Telemetry branch unchanged until fixes and tests pass. No physical router action authorized.

## GREEN candidate — issue #2

CI #49 (47827301451) reproduced the original queue assertion failure at core_hardening.c:284, exit 134. This candidate cancels delayed requests for the original local hostapd object when the real station disconnects or the STA-info record is removed. Other-source requests and their scheduled deadline are retained. The original failing test is unchanged, and an additional two-BSS fixture checks isolation, repeated disconnect and node cleanup. CI results pending; this does not yet validate dispatch-time identity, AP context changes, pacing, or physical radio behavior. The approved Smart Telemetry branch and device remain unchanged.

## CI #50 confirmed GREEN; next context guard

CI #50 (47835759235) passed both jobs, including the exact disconnect assertion, two-BSS cancellation/node removal and same-name APK rollback. This follow-up stores source AP generation and association epoch for paced requests, validates current local association, SSID and RRM mode before pruning/sending, and prunes stale work before admitting another scan. Native tests exercise real enqueue and real SSID status callback, capability fallback and modeled epoch changes. Timer-driven dispatch, reentrant RPC lifetime and target channel changes are not yet independently tested. No physical deployment authorization.

## CI #51 GREEN; timer and target tuple gate

CI #51 (47838534136) passed both jobs including enqueue context/SSID/epoch/capability revalidation and disposable APK upgrade/downgrade. Next candidate revalidates the known SSID/channel/op-class tuple (not individual AP identity, preserving deduplication) at prune/dispatch and excludes disabled targets. The native fixture uses real uloop callbacks and monotonic clock; wraps only the terminal radio RPC. Tests cover pacing after failed RPC, duplicate AP removal, target channel change and stale source generation before dispatch. Wall-clock watchdog bounds the fixture. No physical RF or reentrant live RPC lifetime evidence is claimed. CI pending.

## Cross-band policy audit — RED-first

CI #52 passed native timer and scratch package tests. Static audit of `find_better_candidate()` found that `ev->si_other` and `ev->select_reasons` are written for each eligible candidate before winner ranking. A final eligible non-winner can overwrite the event. Added actual `usteer_check_request` fixture with event capture, cross-band threshold, missing/stale/future samples, SSID, capacity, minimum SNR, healthy-band retention, disabled probe/association flags and explicit min_snr exception. Final assertion requires event attribution to the actual best high-band candidate. No policy changes in this commit. Full observe-only runtime/real reentrant RPC still pending. Laboratory only.

## Cross-band event attribution — GREEN candidate

CI #53 (47851891267) passed eligibility matrix and failed exactly at steering_policy.c:204, last_event.si_other == &best. The fix moves event attribution after candidate ranking, without changing ranking or eligibility. Retains RED assertion and adds mixed band reason masks, reversed traversal and no-candidate cases. CI pending. No promotion or deployment.

Observe-only audit: aggressiveness=0 is insufficient by itself; min_snr association/periodic kick, load_kick_enabled and per-MAC overrides are independent. Initial passive profile also disables probe/assoc steering, band_steering_interval, roam_scan_snr, roam_trigger_snr, link_measurement_interval and target_measurement_enabled, uses local_mode=1 and clears per-MAC aggressiveness overrides. This is a proposed profile, not an applied config. Need runtime validation, including unsolicited BTM queries, remote exchange and reload/transition behavior.

## Strict passive profile — RED-first (#3)

CI #54 (47873563798) passed integration and SDK build; exact native winner-and-reasons assertion and all Beacon tests passed. Separate issue #3 covers strict observation. The current proposed combination of passive settings is exercised against the real BTM query receive and processing callback, with final BTM helper intercepted. Positive control expects one normal solicited non-imminent response; after transition, queued and fresh queries are expected to produce no additional BTM helper calls. Existing behavior may fail the first passive assertion; this is a proposed strict-profile contract, not a claim of upstream protocol violation. No production code changes in this commit. An explicit opt-in strict profile rather than silently changing default BTM behavior remains the intended approach.

## Issue #3 — explicit BTM reply suppression GREEN candidate

CI #54 passed ranking attribution and all Beacon tests. CI #55 (47874849087) passed the normal BTM query positive control, then failed exactly at core_hardening.c:602 (`btm_reply_calls == 1`). Add opt-in `suppress_btm_query_replies` (default false from zero-initialized config), UCI and ubus mapping. Suppress enqueue and dispatch, free pending work when the callback runs; retain ordinary solicited replies at aggression zero when flag is off. Test explicit on/off and fresh/queued query behavior. This is one component of the strict passive profile, not a global mode or proof of no RF transmissions. A rapid enable/disable before the next dispatch, active Beacon queue transition, all other passive paths and integration mapping still need dedicated verification. CI pending; no deployment.

## CI #56 GREEN; configuration transition invalidation

CI #56 (47875911571) passed both jobs and native normal/strict BTM controls. Next candidate invalidates pending BTM queries on accepted false->true suppression and paced Beacon requests when both roam scan/trigger thresholds become zero from an enabled state. Process-local generation stamps prevent rapid off/on resurrection without freeing lists in the config callback. Native tests model the invalidation hook and actual query/timer dispatch; private ubus regression tests flag default, update, invalid type, opt-out and full reset. UCI mapping checked statically. This is not a universal passivity gate: per-MAC transitions, pending kick/reset state, actual nested RPC, real UCI init execution and physical RF remain to validate. Already issued RPCs cannot be recalled. CI pending; no deployment.

## CI #57 GREEN; passive action matrix and pending kick RED-first

CI #57 (47881450478) passed both jobs, Beacon/BTM config generation regressions and private ubus config tests. Static review: effective aggression reload replaces station level but does not clear pending kick_time; periodic kick loop only clears it when it observes level <4. A 4->0->4 transition before the next policy cycle may revive the old kick. Added native passive request/periodic matrix with final action helpers intercepted, real per-MAC override setter and effective-aggression reload; final assertion checks old kick cannot execute after rapid transition. No production changes. CI pending. Actual nested RPC and real RF remain unverified.

## CI #58 RED; immediate kick cancellation GREEN candidate

CI #58 (47883260755) passed passive request and periodic action matrix, then failed exactly at core_hardening.c:753 (`!kick_calls && !si->kick_time`). Apply periodic policy's existing level <4 kick cancellation during effective aggression reload, after per-MAC override resolution. Retain original red assertion; add level 4 preservation, global change masked by override, level 3 cancellation, and fresh eligible kick positive control. This does not cancel an already transmitted BTM request, nor yet protect all in-flight RPC post-return writes against config changes. Per-client queued measurements, remote exchange transition and real UCI init execution also need review. CI pending; no deployment.

## CI #59 GREEN; in-flight BTM policy change RED-first

CI #59 (47883918781) passed passive action matrix, effective aggression reload cancellation and positive controls. Static review: band/roam BTM completion validates observed association epoch but uses the current aggression level to arm a kick, even if the original BTM was non-coercive. Band interval is not rechecked after synchronous reply. Add native steering-policy fixture with modeled changes inside intercepted hostapd RPC: level 1->4, and band interval enabled->disabled. Assert no delayed kick from old decision. Original behavior unmodified. Real private libubus tests prove DATA callback reentry and deferred notifications/removal, not that set_config can reenter these BTM calls. This is a defensive policy contract, not proof of a live race. CI pending; no deployment.

## CI #60 RED; BTM completion authorization GREEN candidate

CI #60 (47885371848) reproduced modeled level 1->4 change at steering_policy.c:392 (`!si.kick_time`). Capture original aggression and accepted config generation before band/roam BTM RPC; only arm a delayed local kick if original level was four, effective level and generation still match, respective policy is enabled and existing association guard passes. Keep cooldown for actual RPC transmission. Stop band loop when disabled and guard post-scan state advance against changed config. Accepted no-op config transactions conservatively invalidate in-flight kick authorization. Tests retain original RED and add same-value config generation change plus unchanged active positive control. Actual config handler reentry during BTM is not demonstrated; targeted roaming path and transitions of remote exchange still need dedicated runtime evidence. No physical deployment; CI pending.

## CI #61 GREEN; local-only remote transition RED-first

CI #61 (47886638853) passed native obsolete BTM completion and unchanged active control, all earlier regressions and ARM build. Static review of remote.c: periodic sender and receive path check local_mode, but event-driven usteer_send_sta_update does not; usteer_interface_init returns early on local_mode without retiring existing socket or timers. Add native fixture with no configured interfaces and an anonymous AF_UNIX datagram socketpair (no network traffic), real event sender, active serialization positive control, local-mode serialization suppression assertion, and socket/timer retirement checks. This reproduces a local-only contract, not observed external traffic. No production changes. Remote cache lifecycle and dedicated targeted roaming regression remain pending. CI pending; no physical deployment.

## CI #62 RED; local-only transport shutdown GREEN candidate

CI #62 (47894009134) passed active serialization control then failed exactly at remote_oom.c:325 (`msg_seq == seq`). Add local_mode guard at event sender and final transport boundary, explicit fd=-1 ownership, close/cancel on local config, no local timer reschedule, and purge remote nodes/empty hosts via existing node lifecycle. Fix missing free of owned remote RRM advertisement during node retirement. Start active socket before first periodic send; skip sends without registered transport. Add cache purge and repeated shutdown checks to original Unix socketpair fixture. No external datagrams used. Re-enable transport and real network/UCI integration still need dedicated testing; synchronous config reentry during BTM not established. CI pending; no physical deployment.

## CI #63 GREEN; remote re-enable and directed roaming controls

CI #63 (47897162638) passed local sender suppression, remote node/empty-host cleanup, repeated shutdown and fd/timer retirement under native sanitizers, and ARM build. Add tests only: real remote initialization/reload with usock replaced by loopback-only ephemeral IPv4 UDP binding; simulated bind failure followed by explicit re-init, resumed serialization, synthetic receive after reactivation and rejection in local mode. No external traffic. Dedicated directed roam state-machine fixture uses an eligible synthetic target, intercepts only final action helper, and models level 1->4, config generation changes and disabled roam thresholds during BTM; unchanged level 4 positive control. Neither fixture proves actual radio traffic or config RPC reentry. No production changes. CI pending; IPv6, real multi-AP transport, UCI execution and physical W6x still unverified.

## CI #64 GREEN; UCI integration candidate

CI #64 (47898449382) passed directed roaming state-machine controls and remote IPv4 loopback recovery, receive gating, integration and ARM build. Compare init script against all ubus config fields: missing target_measurement_enabled, roam_beacon_req_interval and reassociation_delay. Map these fields and document opt-in target measurement. Add complete scalar/array source mapping guard and shell fixture executing candidate init functions with modeled UCI/ifstatus inputs, pinned jshn serializer and real private ubus set/get round trip. Test passive values, explicit opt-in and omitted defaults. This is not an actual UCI DB/procd/OpenWrt runtime test. CI pending; no deployment.

### UCI fixture portability follow-up

Static verification at ee54fcf found 50 config API fields and no missing init mapping. Inspected pinned libubox sh/jshn.sh (7dd127841e82eb1cfb61185da37dde7b9bd9ba6d): it uses [[, let and pattern substitution unsupported by Ubuntu dash. Execute fixture under bash, which supports the relevant ash extensions; no production init interpreter change. This is lab portability, not native OpenWrt UCI/procd evidence. No workflow run yet visible for ee54fcf at inspection. CI still required.

## Independent WSL audit — A1 package mode blocker

Independent audit of 989902e reproduced native tests and CI #67 APK byte-for-byte (SHA256 7e27763c3d600eb3c955fe74df8708732077a2aa3520561369d074bd99c7d37f). Actual extracted init mode 0644, baseline 0755; Git source mode was 100644. Previous no-scripts transactions and shell-sourced UCI fixtures missed executable permissions. Correct source mode and explicitly install config as data and init/daemon as executables. Build now extracts actual candidate APK offline in private scratch directory and requires exact 0755/0755/0644 modes before proceeding. This is an unsigned internal laboratory revision only; r21 is not approved for release, merge or deployment. Assign a distinct package revision and refresh all version-pinned evidence before final acceptance. CI and independent service lifecycle validation with real procd/hooks remain pending. A2/A3 static findings require dedicated regression review; A4 remote bind recovery remains tracked. No physical action.

## Audit A2 — signed Beacon interval

CI #69 (47918316037), test-only 6980944, RED: JSON -1 accepted with status 0; positive values above INT32_MAX rejected by pinned JSON converter's INT64 type, not scalar validation. Add daemon U32 bound before mutation (zero preserved), defensively clamp 64-bit remaining delay before signed uloop call. Add binary INT32 high-bit tests for both RPC methods and modeled UCI/jshn round-trip invalid values, plus scalar boundary tests. Await GREEN; no target RF or procd claim.

## Audit A3 — origin-specific pending kick authorization

CI #68 and #70 both GREEN; actual extracted candidate init 0755, config 0644, same-name scratch transaction passed. A2 bounds and atomic rejection PASS. Test-only commit 81386e0 (CI #71) reproduces directed roaming disable/re-enable while effective MAC aggression stays four; run was pending at correction preparation. Track band/roam origin on actual BTM arming; reject unknown or disabled origin at both config reload and periodic dispatch, clear origin together with deadline on cancellation/disconnect/failed kick. Fixtures verify actual band/roam arming, retained MAC override, cross-policy preservation, disable/re-enable, dispatch fallback and unchanged active control. No RF or production deployment evidence. CI pending.

## Audit A4 — bounded remote transport recovery

CI #71 confirmed expected A3 assertion failure; CI #72 native integration GREEN, including origin-specific cancellation and dispatch guards; ARM build pending at preparation. Test-only b93f822 (CI #73) requires a retry pending after injected IPv4 loopback bind failure, then dispatches real uloop timer with shortened lab deadline, not another config reload. Add fixed 30s retry after bind/registration failure, explicit unavailable log, no change to send/receive protocol, local-mode cancellation. Fixture covers repeat failure, automatic recovery, explicit reload and cancel while pending. No external datagrams, no IPv6 or real multi-AP interoperability evidence. Retry does not address local-ID generation or later runtime socket faults. CI pending.

## Audit A4 test correction and r22 candidate

CI #74 failed on the second bind assertion after the initial retry was correctly scheduled. Pinned libubox uloop.c:666-687 runs a single iteration when uloop_run_timeout is nonnegative; it may return after waiting but before processing the newly due timeout. 03f609c uses a full uloop_run with an independent bounded stop timer, also shortening the pending retry before testing cancellation. CI #75 pending at revision preparation. No production change in this fixture correction. A3 CI #72 fully GREEN. Advance package/diagnostics and version-pinned fixture/ABI/rollback identities to 0.2.0-r22; retain original r1 reference APK checksum and source/feed pins. Include extracted permission record in unsigned artifact manifest and reject missing or incorrect mode evidence. r22 requires a new full CI and independent review before acceptance. No merge, release, signing or physical deployment.

## Audit A5 — managed startup readiness

Independent r22 guest reproduced invalid restart leaving new process active with default policy while persisted UCI rejected. Issue #5 blocks PR #4. CI #77 failed in fixture argv decoding, corrected 5d1e5e1; CI #78 RED at expected assertion `A5 invalid managed startup never publishes defaults`, effective local_mode=false, aggression=1, Beacon interval=2000. Managed init serializes one snapshot in isolated jshn subshell, uses daemon -C preflight then -c exact snapshot. Both use same C validation; initial apply precedes operational ubus registration and hostapd discovery. Reload uses existing config RPC without changing procd command, rejected runtime update preserves process. rc.common discards start_service status, so service_started propagates preflight failure and checks operational ubus readiness. Legacy bare CLI preserved. Strict numeric/boolean serialization guards against jshn coercion. Native modeled init/procd only; real rc.common, hook, invalid reboot/restart, timing, process identity and stale object edge cases require independent guest tests. No physical deployment.

### A5 follow-up and residual A3 (2026-12-08)

Independent r22 ARM64 VM reported invalid restart leaves daemon in defaults while invalid reload preserves the accepted profile. CI #78 reproduces published defaults; #79 GREEN with managed startup preflight and application before operational registration. CI #80 RED on residual BTM origin after refusal; 688633d replaces deadline-only clear with shared pending authorization cancellation, CI #81 pending at preparation. Additional native test runs actual reload_service against the real managed daemon on private ubus, modeling only procd running state; rejects invalid and malformed UCI while preserving live configuration, and applies valid reload without replacing process. This is not an OpenWrt service lifecycle test. Retain legacy direct CLI compatibility; managed procd always supplies a validated snapshot. Actual cold boot, restart, upgrade/downgrade and boot after induced-fault rollback remain required. No physical deployment.

### r23 candidate preparation (A5 and residual A3)

The r22 artifact at d56d01f is an independently reproduced but operationally rejected historical artifact. CI #82 failed at the native reload assertion because the pinned ubus CLI returned shell status 254 (-2) with Invalid argument instead of the packaged OpenWrt status 2. Test-only 408c5c3 accepts only those statuses with the explicit rejection diagnostic and independently compares the complete live configuration and process state. Retain all original regression checks and strict payload-mode manifest. Advance active package, diagnostic and version-pinned fixtures to 0.2.0-r23, preserving historical source, SDK/feed pins and original r1 APK hash. No schema change. A new full CI and independent operational acceptance are required; r23 is not an approved release.
