# r24 final bounded lab acceptance and operator handoff — 2026-12-11

**LAB_ACCEPTED (defined test scope); PRODUCTION_BLOCKED.** This document records acceptance, not a new CI, package, release or authorization. Candidate 35c9543293e2bd028c979664d9f889d96fbff8b8, tree 58de7a95cef47fbdf462126e2bf5476fa66c1ee8. PR #4 draft/unmerged. Implementation branch tested at 1a1a9fd22fc13bd10f2194dc40ac9a6497cf2777. See ci/r24-release-manifest/LAB-CLOSEOUT.md for historical evidence and ci/r24-installer/LOCAL-RECOVERY.md for stop rules.

## Final complementary gate

Run 48778788241 / job 149961453810 / 1a1a9fd22fc13bd10f2194dc40ac9a6497cf2777: SUCCESS. Sixteen PASS result lines, including both real signed APK SDK control metadata/hooks equivalence, decoded dependency change rejected, decoded hook change rejected, truncated and wrong valid APK rejection, offline CLI, private staging, independent fingerprint and forged receipt rejection. Artifact 16519794946, GitHub-published digest sha256:ba28aeada38362f61f9f1983d513320fc4a5817625d8f55207d8d8388dc6b207; exact job log lines inspected; archive not independently downloaded/rehashed. Decoded mutation controls are not altered signed APK fixtures. SDK-visible representation, not formal raw ADB equivalence or a production key.

This accepts the bounded lab work (including separately accepted 25 + 12 + 11 native interface phases). It does not certify every combination on the latest integrated tree, arbitrary APK interruption, physical flash, RF, external writers or actual management continuity. No more general lab matrices unless a concrete production gate reproduces a defect.

## G1: reuse the actual target evidence

Issue #8 comments 7588503329 and 7588746073, dated 2026-12-10, record user-executed read-only observations, not independently attested. Firmware 25.12.6 r33311-981c978eff, mediatek/filogic, aarch64_cortex-a53, kernel 6.12.112. Baseline installed ELF matches rebuilt r1 (9cae5d8dcc9e06f5330732c78a73f077363386c8852fcd8a4db70919705561ec); original r1 content identity matches observed world pin. All six direct dependency names and seven SONAME paths observed. Actual LuCI depends on libc, luci-base and virtual usteer, reverse dependency on usteer-ng observed; r24 provides usteer. Bare LuCI-shaped synthetic solver run 48564311580 succeeded, but did not model actual luci-base or full installed DB. Observed 39508 KiB free overlay and 527404 KiB available memory are snapshots, not a staging budget.

No need to repeat unchanged V2 fields. Missing:
1. With explicit operator authorization, privately capture the exact installed APK metadata/database and world/architecture necessary for a faithful offline resolver clone; verify current APK version and capture consistency. Establish actual file locations from the target before collecting; do not guess or copy keys/config directories wholesale. Do not send raw database/world to public issue or GitHub CI. If exact private clone cannot be established, G1 stays blocked.
2. In a disposable offline root with trusted same-version SDK APK, real signed candidate and rollback, verify solver plans for upgrade and downgrade, requiring only usteer-ng replacement, preserving all other package identities and world constraints (including virtual usteer, LuCI and content pins). Do not use trust bypass, remove pins, alter production world or substitute synthetic dependencies. Solver-only evidence is not actual hook execution; do not execute target hooks on an administration host.
3. Verify actual ELF/provider architecture, symbols and compatibility from privately obtained exact files or equivalent complete evidence. Actual libraries and their transitive dependencies, not just names or path presence. Do not use a live candidate execution as a shortcut.
4. Measure actual protected staging/backup byte requirements and target free space with explicit reserve for APK operations. Refresh only changing observations (world/DB fingerprints, free space, service, effective profile) just before an approved transaction. No invented minimum.

## G2: choose signer custody before creating any keys

Recommend a private user-controlled workstation (local Linux/WSL if available), with trusted pinned SDK and OpenSSL, not a public CI runner or chat. User decides custody/backup and approves creation or use of a dedicated signing key. Do not share the private key or passphrase. Independent public fingerprint means separately recorded SHA256 of DER public-key representation, not a value accepted solely from the bundle itself.

Preserve exact original CI #90 artifact 16312931848 (run 48361924294), published digest sha256:c377dcc5da907886a5d01e0bde27976de79b709c98491a483490fc32d3db78d4; available when checked; expiry 2027-01-08T17:33:09Z. Retain externally and verify hashes before use. Exact original packages: r24 3888e35fe39da151db6f45066afd9c1175163fb73fd798838cb1bf72aec8cd66; reconstructed r1 bfb4a9e64ae769dad1ca0ba934eacc128a860528294e4e5a1b472ea59131549c. No substitute if unavailable.

Prepare copies only, sign both, sign manifest using schema in ci/r24-release-manifest/verify_manifest.py, run unified offline CLI check/stage/status with independently recorded fingerprint and trusted SDK. Keep the original and signed bytes/manifest. Current CLI always refuses production apply/confirm/recover; no key generated in this round. Exact production bundle and target trust binding must be validated before a reviewed production installer can be authorized.

## G3/G4/G5/G6: operator decisions and sequencing

G3 lab accepted, production blocked: actual target closure, signed inputs, space, private staging, local access, explicit apply/confirm and state preservation required. Production implementation must retain the bounded lab behavior and fail closed. No new daemon version is implied.

G4: accept or reject residual hostapd management effects explicitly. r24 sends rrm_nr_set, notify_response and bss_mgmt_enable even with passive scalar profile; no claim of absolute no hostapd writes or RF silence. If absolute no hostapd writes is required, stop and reassess candidate instead of changing policy silently. RF validation needs suitable controlled radio environment, independent of no-NIC guest. Do not assume user accepts effects.

G5: separately approve independent local wired/rescue method for exact physical W6x, known-good external backup, maintenance window, and pilot. No remote-only first upgrade. Verify local access, client Wi-Fi, DNS/AdGuard, Tailscale, LuCI, package/profile and stability; confirm only after accepted observations. No guessed partition or flash procedures. No action in this handoff touches W6x.

G6: no merge, tag or release until actual production gates accepted and explicit consent.

## Next immediate decision

Ask for explicit authorization for a minimal read-only G1 collection with the raw clone kept privately on the user's workstation, then prepare the precise steps for that environment. This is not permission to install packages, change UCI, restart services, export credentials, access hardware directly or sign production artifacts. If the user prefers to defer, stop at lab acceptance. A percentage of lab work is not a physical readiness metric.
