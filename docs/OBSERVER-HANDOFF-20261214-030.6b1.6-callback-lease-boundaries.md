# Observer incremental handoff — 030.6b1.6 first callback boundary increment, 2026-12-14 BRT

## Unified workflow

Operator explicitly accepted frozen physical r24 passive/local W6x baseline. PHYSICAL_BASELINE_ACCEPTED, G1/G2 PASS, G3/G4/G5 PASS WITH ACCEPTED RESIDUALS, G6 HOLD. #8 administrative/archive/recovery only; #9 active development, no merge. Exact r24 35c9543293e2bd028c979664d9f889d96fbff8b8/tree 58de7a95cef47fbdf462126e2bf5476fa66c1ee8. PR4 exact head/base, draft/unmerged. [Acceptance](https://github.com/HighwindBR/usteer-smart/issues/8#issuecomment-7710485338), [L10 receipt](https://github.com/HighwindBR/usteer-smart/issues/8#issuecomment-7714064723). Six priority GitHub ZIPs recovered independently verified SHA256/size/CRC and packaged for external custody; operator durable save confirmation pending. [Unified roadmap, L01–L12, recovery and G6 plan](https://github.com/HighwindBR/usteer-smart/blob/bbf34a4f278d723aeba681989e651aec6366c78c/docs/USTEER-SMART-UNIFIED-ROADMAP-20261214.md). No new physical tests, no new demonstrated shared r24 defect.

Initial Observer HEAD c280e53f62f7a857a5d63e52a1b367e39d1ca699 / tree 644340a25fb3be477397771e6d4ab819a6760daf; prior .5h offline PASS. New code 5f4a2f0b51164513244905b94d220b60d02fd927 / tree a11824f2fcd84daeeb371a5f59ad4476bd7d669f. Compare code 110 ahead / 0 behind exact r24, 110 changed files. Docs-only commits follow.

## .6 first increment — actual callback boundary, synthetic authority only

Lab-guarded local_node.c calls obs_daemon_capture_pending immediately after dropping old completed AP capture and before existing ubus_invoke_async(get_clients). Does not alter legacy epoch/revision, request sequence or polling. daemon_lifetime.[ch] emits PENDING, REVOKE (revision/config/gap path), TERMINAL (fault/stop) through a dedicated fixture-only sink when USTEER_OBSERVER_BOUNDARY_FIXTURE is defined; prior strict-coordinator fixture sink preserved. Non-fixture daemon receives no lease owner/authority; no production RPC, new action, new timer, measurement or policy call. The default build retains no Observer symbols; native lab build isolation PASS in existing scope. Do not confuse this with live owner integration.

Shared synthetic replay extracted mechanically to tests/observer_lease_replay_fixture.h, reused by offline regression and native tests/observer_lease_boundary.c. Native sink has independent synthetic session 9001 and deterministic clock/RF; qualified actual lease coordinator established by previously tested synthetic sequence only. Actual callback events can destroy this synthetic state, never grant evidence. PENDING invokes obs_lease_coord_tick with unavailable sources; REVOKE explicit invalidate; TERMINAL explicit stop. Checks both generations, dependent stores, empty/error reads and terminal fence. Validate-only byte-identical positive control. No synthetic direct renewal applied to real daemon capture. New native test checks actual stable prior capture dropped and both synthetic lease domains revoked before DATA without epoch/revision churn; subsequent actual DATA/STATUS still preserve epoch. Actual association revision, accepted config vs validate-only, fault, stop, broker EOF after prior pending and before delegated loss callback also exercised. Existing private broker pinned libubus, no physical RF. The lease owner is linked only to the test executable, not the CMake daemon target.

CI exact code:
- [Offline 49394003886](https://github.com/HighwindBR/usteer-smart/actions/runs/49394003886), job 152025553354, GREEN 85 PASS markers =81 functional+4 size, logs read.
- [Native 49394003964](https://github.com/HighwindBR/usteer-smart/actions/runs/49394003964), job 152025553902, GREEN 105 PASS markers =101 functional+4 build, logs read. Six new groups:
  - actual get_clients pending drops prior capture and revokes both synthetic lease domains before DATA without epoch churn
  - actual association revision revokes qualified lease owner
  - actual validate-only preserves lease state; accepted configuration revokes both domains
  - actual daemon fault terminally clears lease owner
  - actual daemon stop terminally clears lease owner
  - actual broker EOF terminally stops previously revoked lease owner before delegated loss callback
- Sizes unchanged: strict coordinator 65944 B, lease gate 3672 B, lease coordinator 67088 B. No ARM/RSS/CPU claim.
- CI runner warned pinned checkout action targets deprecated Node.js 20 and was forced to Node.js 24. Successful runs, track in L12 dependency review rather than change pinned dependency without validation.

## Remaining gates / next increment

.6 first callback boundary increment PASS within native fixture scope; global integration remains PARTIAL. Next inspect all callback/session/source boundaries and design bounded live owner binding with explicit unavailable state until independently valid authority exists, including pre-RPC synchronous pending loss, overlap/reentrancy, config/peer/context/fault/stop and stale owner identity. Consider test-only symbol isolation strengthening, verify no fixture/lease owner link in actual daemon. No synthetic authority in main, no weakened TTL, no suppression of pending, no relabeling RF. B-TOPO-01 BLOCKED strict operational authority; B-SCOPE-START-01 OPEN; B-CAP/B-CTX/B-CENSUS PARTIAL; B-RF OPEN; B-LEASE-LIVE-01 PARTIAL synthetic. .6c wire/ACL, .6d paired zero-additional-action, .6e replay, .6f ARM/ABI, .6g resources/stability, .7 independent review remain. No new production RPC, install, measurement, steering, UCI/wpad, restart/rollback, signing/key, merge/tag/release or branch deletion/default change. No r25. Recheck HEAD/#8/#9/#4 before continuing; no repeated tests without hypothesis.
