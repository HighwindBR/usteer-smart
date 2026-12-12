# r24 production watchdog integration delta — preparation only

Candidate remains 35c9543293e2bd028c979664d9f889d96fbff8b8. Do not enable production CLI or remove lab guards. This document specifies the next integrated implementation; it is not approval or executable recovery.

## Clock and lock
The existing lab transaction.sh uses integer /proc/uptime and boot_id. The separate production_clock.sh preparation module validates both and uses integer centiseconds of CLOCK_BOOTTIME semantics. Caller sets LC_ALL=C and treats unreadable/malformed observations as errors, never as wall-clock fallback. Do not log raw boot identity. Use a single canonical unit throughout the new journal, distinct from the old lab format. Arm 30–3600 seconds; convert to centiseconds once. Under a stable, never-unlinked cooperative lock, reload and validate the bound journal, verify transaction-specific evidence, and sample boot/time immediately before the decision. Equality is expired. Claim/confirm are mutually exclusive. The decision may precede the completion of fsync; distinguish timely decision from durable result. Uncertain persistence is not success and requires inspection. A busy worker must not be killed merely to meet the deadline: watchdog can wait for exclusion, but confirmation cannot bypass the expired deadline. No promise of completing rollback by the deadline.

## Supervision and recovery
Use the existing native lab procd architecture as the starting point in a freshly booted, isolated OpenWrt VM, not in PRoot. Foreground worker supervised independently of SSH; require service readiness and a transaction-bound acknowledgement before ARM, not just a PID. Explicit restart policy, bounded retry and observable exhaustion; prevent automatic new transactions on restart. Test disconnect, worker death, supervisor death/restart, stuck worker and reboot in a disposable VM with console independent of the administrative session. A respawn setting alone is not proof of recovery. If supervision is lost, deny new mutations/confirmation until independently revalidated; preserve evidence.

After acquiring the transaction-wide lock and checking independent original backup, candidate expectations, package plan and journal binding:
- ORIGINAL_STAGED: no mutation, no automatic ARM.
- ARMED / PROFILE_READY expired or boot changed: NEEDS_LOCAL_RECOVERY under the accepted transition contract.
- MIGRATION_INFLIGHT / UPGRADE_INFLIGHT / RECOVERY_INFLIGHT: NEEDS_LOCAL_RECOVERY if worker is no longer active; never replay on an uncertain outcome.
- CANDIDATE_READY expired or boot changed: only claim rollback if the complete candidate checkpoint is independently revalidated; otherwise local recovery.
- RECOVERING: only resume a provably pre-mutation claim after revalidating the bound complete candidate and rollback prerequisites; ambiguity goes to local recovery. Existing model does not define reconciliation from this state.
- RECOVERY_APK_DONE: never replay APK. Verify known old package identities, original config and protected state, then only independently validated, idempotent post-APK restoration; ambiguity goes to local recovery. Existing model does not define reconciliation from this state.
- CONFIRMED / RECOVERED / NEEDS_LOCAL_RECOVERY: no autonomous new mutation.

Restore exact pre-migration raw UCI, metadata and sidecar policy, not the lab's passive baseline. Compare candidate against separately authored expected profile, not original. Verify actual world pin and every unrelated constraint, old/candidate package and ELF identity, init, enabled/running state, effective config, protected inventory. Reuse native hooks only in isolated full guest and record actual ordering. A database snapshot is not a command to overwrite the live DB.

## Next executable integration
Reuse existing installer native VM harness and its signed disposable APKs; keep all guest-only checks. Build the new adapter and transaction-wide lock into one disposable transaction, stage original before migration, use native UCI with isolated deltas and native hooks. Test one normal confirm and one unconfirmed completed-candidate recovery, both sidecar states, then targeted failures at boundaries (migration, APK, recovery, journal, supervision). Do not add more disconnected fixtures without a concrete integration blocker. Keep hardlink rejection and native hardlink SKIPs visible; do not alter Android policy.

Linux real-clock fixture v2 completed five PASS, exit 0; synthetic journal only, not native OpenWrt or production. PRoot explicitly bound /proc will observe the Android host kernel if permitted; no independent boot/procd or power-loss proof. G1 remains pending measured concurrent storage peaks and final production-signed solver; G2 signing consent withheld; G4 RF conditional; G5 independent wired management and physical recovery authorization pending; G6 blocked. No production signatures, physical actions, merge, tag or release.
