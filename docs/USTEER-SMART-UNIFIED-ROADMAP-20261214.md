# usteer-smart — unified workflow and accepted baseline, 2026-12-14 BRT

This incremental document supersedes the pending physical-acceptance status and two-conversation operational split in [the frozen 2026-12-12 review](https://github.com/HighwindBR/usteer-smart/blob/d46f848297f796b8b7374a645c61265a932e8801/docs/usteer-smart-review-roadmap-20261212.md), not its evidence, original L01–L12 descriptions or technical limits. The operator explicitly accepted r24 within the passive/local W6x scope. One development workflow, not a branch merge. #8 remains open for administrative, archive and future recovery readiness; #9 active development. Do not repeat accepted tests without a concrete hypothesis.

## Accepted identity and governance

- r24: `35c9543293e2bd028c979664d9f889d96fbff8b8`, tree `58de7a95cef47fbdf462126e2bf5476fa66c1ee8`, branch w6x/upstream-sync-20261207. PHYSICAL_BASELINE_ACCEPTED.
- G1/G2 PASS; G3/G4/G5 PASS WITH ACCEPTED RESIDUALS; G6 HOLD.
- [Technical verdict](https://github.com/HighwindBR/usteer-smart/issues/8#issuecomment-7710314106), [formal acceptance](https://github.com/HighwindBR/usteer-smart/issues/8#issuecomment-7710485338), [synchronization](https://github.com/HighwindBR/usteer-smart/issues/9#issuecomment-7710495118).
- PR4 remains draft/unmerged exact head and base `0a590d3915e52898300cd859a06f0a6140237be6`. #8/#9 and PR4 titles/descriptions updated for status only, preserving historical content, no issue closure or PR state/base/head change.
- Observer branch w6x/smart-steering-observer-0.3.0 initially `c280e53f62f7a857a5d63e52a1b367e39d1ca699`/tree `644340a25fb3be477397771e6d4ab819a6760daf`, exact r24 ancestry. Accepted offline .5h, 81 functional +4 size, prior native 95+4 build. Work resumes .6, not a reset. No new demonstrated shared defect. No r25.
- No W6x intervention, UCI/wpad/firmware, restart/rollback, active measurements, steering, installation, keys/signing, merge/tag/release, branch deletion/default change, production RPC or relaxed contracts. New physical/promotion actions require separate explicit consent.

## Physical evidence and interpretation

Operator-supplied evidence, not direct assistant router access. Five discrete snapshots 13–14 Dec preserve full boot/process identity, 30h38m31s observation window, final system uptime 46h23m42s. Not a continuous history or proof of no leak. Functional 12/12 operator normal-use attestations; passive 15/15, no MAC override/script, installed and running ELF match, independent package/world set comparison. RSS 1132–1140 KiB, HWM 1148 KiB, one thread, final overlay 39472 KiB, tmp 453428 KiB, MemAvailable 673060 KiB; established floors satisfied. Eight diagnostic counters zero; both-band uplink, RF sample age unknown, no downlink/requests. External apartment power interruption A-BOOT-01: ordinary reboot recovery PASS, not interrupted-installation recovery. A-WLAN-01 isolated GTK incident consistent with operator leaving coverage, no RF causal capture. Collector ramoops false positive fixed in external collector v1.1, not daemon. Sidecar regular root owned, accepted mode; origin/content not fully established. No new operational defect attributed to r24.

## Reconciliation L01–L12

| ID | Current state and owner |
|---|---|
| L01 | Accepted physical temporal gate; not retrospective continuous series. Future observability optional, no repeat required. |
| L02 | Passive profile PASS; exhaustive zero additional action trace remains P0 Observer .6d, not inferred from counters. |
| L03 | Normal-use functionality PASS; residual hostapd effects and independent RF untested; no claim of zero frames. Future RF opt-in only. |
| L04 | B-CTX/B-CAP/B-CENSUS PARTIAL; B-RF OPEN. Unknown/missing/stale evidence never qualifies; shared source limitations, no new demonstrated r24 defect. |
| L05 | r24 live_best_effort pagination limitations retained. Observer coherent snapshot/cursor, resource/ARM testing; future Dashboard. |
| L06 | Local-only accepted. Remote/multi-AP activation BLOCKED pending authentication/replay/interop; no change to local_mode. |
| L07 | Recovery residual accepted, physical downgrade untested; original tmpfs staging gone. Fresh read-only preflight and new staged recovery required before any authorized attempt. |
| L08 | Supervised-only; unattended install, interrupted APK/UBIFS, watchdog/global writer exclusion, UART/TFTP untested. Separate design and authorization before wider use. |
| L09 | G6 HOLD; governance proposal pending, no promotion actions. |
| L10 | Six priority ZIPs downloaded and independently verified; durable operator custody confirmation pending. Not a blanket archive of every historical artifact. |
| L11 | Read-only wire/ACL and privacy gate .6c, future dashboard/app separation. |
| L12 | Incremental independent audits, pinned builds/dependencies, supply chain and resource checks; not exhaustive. |

B-TOPO-01 BLOCKED strict authority, B-SCOPE-START-01 OPEN, B-CTX/B-CAP/B-CENSUS PARTIAL shared observability, B-RF OPEN, B-LEASE-LIVE-01 PARTIAL synthetic only. Physical r24 acceptance does not cure those limitations or grant operational authority. Observer can be safely unavailable; never make it qualify by suppressing pending, minting RF identity or weakening TTL. Shared proven base defect would reopen review and require specific decision before candidate change; none demonstrated.

## L10 priority receipt — original bytes, verified 14 Dec

[Issue receipt](https://github.com/HighwindBR/usteer-smart/issues/8#issuecomment-7714064723). All six artifacts were available and not expired when checked, all downloaded via GitHub connector and independently hashed in a separate execution environment. Size and SHA256 matched GitHub metadata; ZIP CRC test passed for all six (172 entries). Original ZIP bytes preserved inside an external-delivery bundle, not committed to repository.

| Artifact | Run | Bytes | Expires UTC | SHA256 |
|---|---|---:|---|---|
| 16519794946 | 48778788241 | 2898 | 2026-12-18T12:03:45Z | ba28aeada38362f61f9f1983d513320fc4a5817625d8f55207d8d8388dc6b207 |
| 16519458141 | 48777296701 | 28003 | 2026-12-18T11:59:44Z | 80ae9a767f3c544dce5973b26f241717fa1671546c4a2b7a98c2afcf4f056e7e |
| 16589417560 | 48913119551 | 23503 | 2026-12-19T01:35:36Z | 921f918ecd79fd598b1894cb26db25ec949c4bce72d26d884e208be59cba06e5 |
| 16589289492 | 48914434919 | 55181 | 2026-12-19T01:48:17Z | ac9a015bb6fc42d47f6f67ac2ee292a64b5743ddb2c7f4c0eb4f7e5f2dbeb51f |
| 16312931848 | 48361924294 | 168522 | 2027-01-08T17:33:09Z | c377dcc5da907886a5d01e0bde27976de79b709c98491a483490fc32d3db78d4 |
| 16313126009 | 48361924294 | 41508 | 2027-01-08T17:29:11Z | 33ead3e4547c843aaf12155f646b9854dd548e5dfc9ad72cdde4111e5bdc1afd |

Bundle usteer-smart-r24-evidence-20261214.zip, 345463 bytes, SHA256 `540f4ec53383cd46478873f6e47e7f069d2f53d3082c54e88903b2a9b86f1532`; contains six original ZIPs, manifest with original metadata and per-member CRC, SHA256SUMS, README. Outer CRC and original nested hashes verified. Operator must save durable external copies and verify after transfer. No private production artifacts or backups included. LAB ONLY; no APK installation.

## L07/L08 future recovery gate (plan only, not commands to execute)

1. On concrete incident, preserve logs and observed state. No blind restart/replay/downgrade. Distinguish failure of service, package database, configuration, staging loss, transport, firmware.
2. Obtain specific authorization for diagnosis. Confirm current boot/process identity, installed/executing ELF, package/world constraints, active configuration and protected-file metadata, storage and memory, access paths and current incident. Compare to preserved external backup/solver evidence locally without exposing raw data. Old boot-bound staging/wrapper cannot be reused.
3. If recovery justified, verify preserved signed r1/r24 bundles and trust, backup integrity, solver exact action and current independent world pin. Prepare new boot-specific staging in RAM, external backup of current state, reviewed rollback/checkpoints; separate authorization for execution, Ethernet and local operator as appropriate. If identity/metadata/solver uncertain, HOLD; no force, database copyback or replay.
4. Verify resulting ELF, package inventory, config, services/functional checks and explicit status after authorized recovery. Do not execute physical rollback merely to complete test coverage. Low-level rescue, autonomous installation and interrupted-installation recovery are separate unproven capabilities.

## L09/G6 governance proposal requirements

Before any promotion: confirm durable artifact custody and exact refs/ancestry; review current PR4 diff and build identities, issue #2/#3/#5/#8 dispositions and retained risks. Prepare versioned fork README replacing unsafe historical allow-untrusted guidance with signed-bundle verification; propose canonical stable/development/lab roles, current branch inventory/unique history retention, branch protection/rules and required CI, releases/signatures/checksums/licensing/SBOM and retention. Preserve immutable commit references and any branch-only evidence before considering cleanup. Review cron/master/default dependencies. Present proposal and obtain explicit consent for each promotion/merge/tag/release/default/protection/ref cleanup/closure action. No such actions authorized or performed now.

## Full roadmap (development / homologation / promotion)

| Version | Development | Homologation | Promotion |
|---|---|---|---|
| 0.0.1 Baseline | historical complete | historical physical r1 | superseded by r24 |
| 0.1.0 Reliability | complete within laboratory scope | incorporated in r24 | no independent release |
| 0.2.0 Smart Telemetry | r24 frozen, complete | physical accepted passive/local | G6 HOLD |
| 0.3.0 Observer | 030.0–.5 offline complete; .6 integration in progress | offline partial, native fixture partial, live/ARM/ACL/trace/resource gates pending | no installation or promotion |
| 0.4.0 Adaptive Steering | planned | not started | not authorized |
| 0.5.0 Dashboard & All-in-One | preliminary component discovery | integrated version not started | not authorized |

Immediate: L10 permanent custody confirmation; 030.6b1.6 bounded callback/session owner with fail-closed unavailable when strict authority missing. Continue .6c read-only wire/ACL, .6d paired zero-new-actions traces, .6e replay, .6f ARM/ABI, .6g RSS/CPU/stack/latency/churn/stability, .7 independent review. Do not use synthetic continuity API for real daemon captures, do not infer RF or topology authority from stable r24 snapshots. G6 governance proposal can progress as documentation only. Preserve all prior evidence and frozen baseline; recheck exact HEAD/#8/#9/#4 before resuming. No additional physical acceptance cycle required.
