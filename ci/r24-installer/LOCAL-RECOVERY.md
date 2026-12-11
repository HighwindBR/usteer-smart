# Local recovery decision procedure — review only, production BLOCKED

This does not authorize a physical operation. Candidate 35c9543293e2bd028c979664d9f889d96fbff8b8 remains frozen. The native interface is still disposable-guest-only. An independent local wired or hardware recovery path must be demonstrated for the particular W6x before the first pilot; a remote-only SSH/Tailscale session is insufficient. Do not use lab keys or lab scripts on the physical router.

## Before a pilot (G1, G2, G3, G5)

- Record current firmware, boot/recovery options, exact installed baseline and package closure, world, service enable/running state, approved passive profile, available overlay and RAM. Reuse the user's V2 inventory; refresh changed items only.
- Obtain an independently verified production-signed rollback and candidate, external copy of the approved manifest and public-key fingerprint, and private known-good configuration backup. Confirm restore compatibility with the exact firmware and layout. A copy stored only on the router is insufficient.
- Demonstrate an independent local access route and suitable rescue method without depending on Wi-Fi, DNS, AdGuard, Tailscale or usteer. Do not guess W6x boot-bank, failsafe, NAND or partition commands. The device-specific rescue path remains unverified.
- Preserve the current LAN/wireless/network/firewall/DNS configuration, LuCI, AdGuard Home and Tailscale. Review expected package hooks and hostapd-management effects. No implicit profile migration or unrelated package upgrades. Arrange exclusive maintenance and operator availability.

## Decision table

| Observation | Operator disposition |
|---|---|
| No active transaction / CHECKED / STAGED | No upgrade authorized by state alone. If abandoned, preserve evidence and review staged artifacts before any later cleanup. |
| PENDING or UPGRADE_INFLIGHT, worker still active | Do not start another APK process, confirm, clear locks or reboot just to provoke recovery. Observe locally and stop if state is inconclusive. |
| CANDIDATE_READY, no confirmation | Allow the already armed bounded watchdog to claim recovery on its documented timeout/reboot condition; do not create a competing recovery writer. |
| RECOVERING / RECOVERY_APK_DONE | Existing known checkpoint recovery may resume under its tested rules; no manual competing APK operation. |
| RECOVERY_INFLIGHT, failed/unknown APK outcome, stale lock, malformed or missing evidence, or NEEDS_LOCAL_RECOVERY | Stop automatic writes. Preserve journal, logs, backups and package-manager evidence. Use independent local access and separately reviewed recovery plan. Never infer atomicity from exit status. |
| CONFIRMED / RECOVERED | Validate actual running package, config, service and local access; VM markers alone do not establish physical recovery. |

## Local diagnostic order for uncertain state

1. Establish local access, determine whether a package-manager or watchdog writer is still active. If uncertain, do not interfere or clear its lock.
2. Preserve evidence externally and privately. Record journal/boot/deadline, package manager output, available space and the exact rollback inputs. Do not publish configuration, credentials, full database or client identifiers.
3. Validate rollback inputs against independent trusted manifest/key and compare installed package DB/world, ELF, init and service, effective profile, protected config and optional sidecar against verified snapshots. Inspect only; do not replay an APK to see whether it works.
4. Matching observations are not proof that the package database is consistent after interrupted writes. A baseline match does not clear NEEDS_LOCAL_RECOVERY; a mismatch or unverifiable input blocks any automatic restoration.
5. If repair is necessary, use a separately approved device-specific recovery plan, with verified backup, package closure and working local access. If that is not established, retain BLOCKED. Do not substitute an unverified firmware flash/reset, force-install, lock deletion or blind downgrade.
6. Accept restoration only after exact previous package/world/config/sidecar/service state plus actual wired management, representative Wi-Fi client, DNS/AdGuard, Tailscale and LuCI checks. Record evidence and obtain explicit operator signoff. Do not mark recovered solely because the old ELF exists.

## Bounded lab implementation

recover --inspect-lab-recovery on the unified guest interface only observes NEEDS_LOCAL_RECOVERY after the lab watchdog exits. It validates the staged signed transfer and copies the known inputs to private RAM scratch for existing baseline checks. Exit 3 means blocked even when the baseline matches. Exit 4 indicates invalid or incomplete inspection evidence. No APK add, journal transition, service restart or persistent configuration change. The synthetic test intentionally leaves an UPGRADE_INFLIGHT marker without performing a partial APK write; therefore it cannot prove rescue from a partially mutated package DB, real NAND failure, power loss or real management-access failure. It also tests corrupted backup refusal. The production procedure remains blocked pending the actual local access/restore prerequisites.
