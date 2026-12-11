# r24 laboratory closeout and remaining production gates

Frozen candidate 35c9543293e2bd028c979664d9f889d96fbff8b8, tree 58de7a95cef47fbdf462126e2bf5476fa66c1ee8; PR #4 draft/unmerged. No r25, physical access, production signing, merge or release.

## Accepted evidence (scope limited)

| Run | Commit | Accepted result |
|---|---|---|
| 48544839759 | frozen r24 | Independent candidate reproduction, native/guest A5/A6 |
| 48647061949 | native trust lab | Real signed native lifecycle and invalid input rejection |
| 48683313003 | 785983c | Native checkpoints and uncertain upgrade refusal |
| 48686863391 / 48687162663 | e17f10c / 9d5d55f | Offline unified CLI and independent trust revalidation |
| 48704818399 | 8a68b5b | 25 phases, six approval refusals, recovery and confirmed reboot |
| 48707999021 | d608311 | 12 phases, effective passive gate and nonpassive confirmation refusal |
| 48777296701 | 4a4b805 | 11 phases, read-only uncertain-state inspection, bad backup refusal, no automatic replay |

Latest evidence artifact 16519458141, published SHA256 80ae9a767f3c544dce5973b26f241717fa1671546c4a2b7a98c2afcf4f056e7e, job 149956357625. Exact final markers checked; ZIP not independently rehashed. Earlier approved runs and artifact identifiers remain in issue #8. Original CI90 candidate and baseline hashes remain mandatory; expired artifacts are a blocker, not permission to substitute.

## Remaining production decisions

- G1: Existing V2 read-only snapshot (2026-12-10) confirms firmware/arch, baseline ELF, dependency names and SONAME paths, relevant world constraints, partial headroom. Not full closure or symbol ABI. Need privately held exact current APK database/world clone or equivalent complete evidence, exact signed upgrade and rollback solver plans, actual ELF/provider ABI, and measured staging/backup space with reserve. No broad duplicate public inventory.
- G2: Operator-controlled signing environment and independently authenticated public-key fingerprint. No private key in chat/repo/CI or reuse of ephemeral lab trust. Preserve original hashes, verify both signed APKs, manifest, file contents/modes and SDK-visible control metadata. Metadata follow-up CI pending.
- G3: Bounded lab workflow accepted (check/stage/apply/explicit confirm/recovery and uncertain-state inspection), not production deployable. Target-side independent production trust, full actual solver plan/space, real external-writer exclusion and acceptance checks remain prerequisites. Host CLI must continue blocking physical mutation.
- G4: Integrated 15-scalar profile accepted in guest. Residual hostapd rrm_nr_set, notify_response and bss_mgmt_enable need operator acceptance and real RF/management evidence. No zero-hostapd-write or on-air guarantee.
- G5: Independent local wired/rescue path, known-good external backup, device-specific restore plan, explicit maintenance/pilot authorization and actual service/client acceptance. See LOCAL-RECOVERY.md. No blind replay, force install, flash or lock clearing.
- G6: Only after G1-G5 accepted and explicit release decision. No merge/tag/release now.

## Stop rule

No further daemon features or broad repeat of historical matrices. Proceed only against a specific remaining gate. Lab success does not authorize physical installation; production readiness is BLOCKED. Next user decisions are explicit read-only evidence collection scope, private signer custody, residual hostapd effects and local rescue path. Do not request private keys, passwords or a public full target DB.
