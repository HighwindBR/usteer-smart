# 0.2.0 Smart Telemetry — bounded closeout, 2026-12-10

**Release BLOCKED; no physical operation authorized.** Candidate frozen at `35c9543293e2bd028c979664d9f889d96fbff8b8`, tree `58de7a95cef47fbdf462126e2bf5476fa66c1ee8`, original APK SHA256 `3888e35fe39da151db6f45066afd9c1175163fb73fd798838cb1bf72aec8cd66`. PR #4 remains draft. Lab branches do not modify candidate.

## Accepted evidence, scoped

- [CI #90](https://github.com/HighwindBR/usteer-smart/actions/runs/48361924294): original reproducible candidate; A5 and A6 bounded native and actual offline ARM64 OpenWrt guest matrix accepted per PR #4 and [CI #24](https://github.com/HighwindBR/usteer-smart/actions/runs/48544839759).
- [Recovery #7](https://github.com/HighwindBR/usteer-smart/actions/runs/48598736412): 50 phases, marker exclusivity, timeout/reboot, confirmation and checkpoints, synthetic uncertain-state refusal.
- [Native Trust #2](https://github.com/HighwindBR/usteer-smart/actions/runs/48647061949): signed real lifecycle, 8 negative preflight controls, no invalid add mutation in tested controls.
- [Integrated Deploy #1](https://github.com/HighwindBR/usteer-smart/actions/runs/48651132745), commit c69ad54331901aface6d218e6508066915359adb: signed autonomous recovery, 50 phases, 34/34 marker cases (17/17), host final marker. Artifact 16459955882 SHA256 1e9d10df9b20e47485d70c8344789d805bf3ac7497c1012d5f87e95526208b7f; locally rehashed and CRC checked 4/4; serial 352053 bytes. Timeout PID 3634, reboot 2957, restored after input repair 4584, resumed claimed 2958, resumed apk_done 2359, fixture-assisted claimed 3101. Ephemeral trust, no hardware, no arbitrary power-loss or external-writer proof.
- Native Trust #1 raw truncated input produced world mutation despite error. Preflight prevents this tested input; native APK atomicity NOT repaired.

## Existing target evidence — do not unnecessarily recollect

- [User-collected V2 inventory](https://github.com/HighwindBR/usteer-smart/issues/8#issuecomment-7588503329), 2026-12-10: firmware 25.12.6, filogic/cortex-a53, kernel 6.12.112, r1 installed ELF matches rebuilt baseline, relevant dependency families and SONAME paths present, service/ubus present. Snapshot only, no direct assistant access.
- [LuCI dependency observations and synthetic solver](https://github.com/HighwindBR/usteer-smart/issues/8#issuecomment-7588746073): LuCI depends on virtual usteer, r24 provides it, real r1 world identity matches rebuilt reference; bare LuCI modeled solver passed, not full installed DB closure.
- Readiness branch c055039178eeaddbdc6218f1460edb624f1b27e9 contains collector, parser, solver model and hook evidence. Refresh only if stale/changed or required for acceptance, via explicitly authorized read-only user collection. Do not publish private inventory or full configuration.

## Mandatory remaining work (proposed sequence, no scope expansion)

| Gate | Deliverable | Acceptance / stop rule |
|---|---|---|
| G1 target closure | Review existing inventory; minimal additional read-only metadata if needed; private actual APK DB/world clone or equivalent evidence | Exact candidate and authentic rollback, full dependency plan preserves LuCI/unrelated packages, actual ELF/provider compatibility, headroom, init state; no bypass. If unavailable, BLOCKED. |
| G2 production trust | User-controlled signing and independently verified public-key fingerprint/manifest | Exact original and signed digests, package identity and preserved payload; approved trusted key, never private key in repo/CI logs/chat; no ephemeral production reuse. |
| G3 bounded installer | Separate reviewed installer + watchdog, explicit dry-run/check and apply/confirm/recovery contracts | Preflight full verify on protected staging, space, versions, configuration and plan; exclude concurrent installer operations, clear external APK writer limitation; durable checkpoints and fail-closed uncertain writes; no auto-confirm before health/access. Rehearse actual signed lifecycle and expected failure/refusal cases in isolated guest. |
| G4 strict passive policy | Review #2/#3 against frozen source and effective config plan; no configuration write yet | Explicit strict observation disables requests/denials/kicks/BTM (including solicited query path)/remote exchange under agreed profile. Native/model evidence is not RF evidence. Verify real hostapd/RF in suitable controlled environment, or remain blocked. Do not infer measured RF sample time from reception. |
| G5 physical pilot | Explicit user authorization, local maintenance window, known-good backup, independent wired/rescue path, approved abort/restore plan | First physical install only after prerequisites accepted; preserve LAN, Wi-Fi, DNS, AdGuard, firewall, Tailscale, LuCI. Verify daemon identity/config, management and representative client behavior; verify no unwanted RF actions and resource stability; confirm only when health/access checks passed. No remote-only first installation. If failure, stop/recover locally. |
| G6 release closeout | Evidence review, updated PR/issue disposition, documented release decision | No merge/tag/release before accepted target gates and explicit approval. Close #2/#3/#5 only according to actual acceptance; #8 tracks physical signoff. |

G1/G2 may proceed in parallel with G3/G4 planning. G5/G6 are dependent, not authorized. No new daemon functionality is required unless a mandatory gate reproduces a real candidate defect.

## Scope boundary

Do not chase exhaustive arbitrary interruption coverage as a prerequisite for claiming the bounded lab daemon result. Actual interrupted APK mutation is a known native package-manager failure risk; safe local recovery and explicit stop rules are mandatory for a physical pilot, not a claim of automatic repair. No guarantee of exact deadline linearization, arbitrary power-loss durability, external package-manager exclusion or true RF semantics from QEMU. Production staging, trust anchor and finalization protocol still need review. If safe pilot requirements cannot be met, keep release blocked; do not lower the bar. Continuous stress, multi-AP production rollout, new calibration and adaptive scoring are later work, not new automatic r24 requirements.

## Original roadmap and effort interpretation

Baseline delivered; Reliability code tested in lab; Smart Telemetry features implemented and frozen; Observer, Adaptive Steering and Dashboard & All-in-One not yet initiated as separate releases. Telemetry r1-r6: measurement semantics/provenance/quality, conservative correlation, manual opt-in target measurement. RC1/RC2: inherited lifecycle/memory/config/API/remote robustness, upstream reconciliation and independent audits. Deployment infrastructure (solver, signed preflight, recovery, QEMU) is reusable across subsequent versions. Future Observer is a read-only shadow decision layer using telemetry; Adaptive Steering adds controlled closed-loop actions with hysteresis, destination quality and anti-ping-pong; dashboard/app is separate UI/API/product work. Do not expand telemetry to adaptive policy or full app. No percentages imply exact completion or measured effort.
