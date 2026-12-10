# Installer contract for r24 — review only, not executable

Status: BLOCKED. Frozen source 35c9543293e2bd028c979664d9f889d96fbff8b8. No production key, physical install, merge, or release authorized. This contract refines G1–G6 in CLOSEOUT.md, not a new feature of the daemon.

## Inputs and independent trust

Require signed r1 and r24 from exact approved source packages (CI #90 original hashes in CLOSEOUT.md); verify signed payload/mode equivalence, exact package version/architecture and independently authenticated release manifest and public-key fingerprint. Signing must be under user-approved custody outside the repository/CI artifacts; ephemeral lab keys are not production anchors. Check both upgrade and recovery inputs before preparing a transaction. Preserve original bytes and evidence. Treat unknown or mismatched fields as blocked, not warnings.

## Interface and transitions

Separate a non-mutating check mode from staging, apply, explicit confirmation, and local recovery. Check mode reports individual gates and a final decision; it never installs, changes UCI/world/keys, restarts anything or grants authorization. Staging is a separate approved operation, must not restart network/services, and protects exact verified APKs and recovery artifacts from modification. Apply requires a fresh successful check, matching state fingerprint, explicit approval, and working independent local recovery. No automated first deployment over remote-only access.

| State | Required evidence / permitted transition |
|---|---|
| BLOCKED | Missing trust, target closure, passive contract, recovery path or approval. No mutation. |
| CHECKED | Verified inputs; exact target solver plan and baseline identity; target fingerprint fresh. Not authorization. |
| STAGED | Backups and rollback input durable, strict verification passed, adequate free space, installer exclusivity, approved profile. |
| PENDING | Watchdog armed independently of initiating session before upgrade, deadline and transaction identity recorded. |
| UPGRADE_INFLIGHT | No blind retry; do not confirm if package-manager outcome uncertain. |
| CANDIDATE_READY | Upgrade complete, exact running binary and package, expected effective profile, stable process and access checks. |
| CONFIRMED | Explicit user/operator confirmation within authorized window; mutually exclusive with rollback. |
| RECOVERING | Exclusive rollback claim; revalidate staged recovery input, use known-safe checkpoints; uncertain APK write requires local recovery. |
| RECOVERED | Exact prior baseline and service state verified, functional management and client access confirmed. |
| NEEDS_LOCAL_RECOVERY | Failed/inconclusive state preserved; stop automatic mutation, restore using separately reviewed local rescue plan. |

## Target closure and read-only check report

Reuse existing V2 user collection and LuCI relation evidence documented in issue #8, rather than asking for duplicate broad dumps. A fresh minimal recheck is needed if state changes. Report firmware/build/arch/kernel, APK version, installed daemon identity, effective profile checks, direct and transitive/reverse dependency plan, available overlay/RAM, baseline enable/running/ubus status, and explicit independent access readiness. Compare actual package-manager plan in private disposable clone or equivalent full evidence; modeled names/SONAMEs are not actual ABI or full closure. Do not publish credentials, private configuration, full DB or client identifiers. A missing evidence item remains BLOCKED. Exact space budget depends on staged artifacts, backup size and filesystem reserve; no invented minimum.

## State to preserve and validate

Package set and exact prior world constraints, relevant UCI and optional .apk-new (presence and bytes), init/enable state, original binary and effective profile, LuCI, management access and network health. First pilot must not modify wireless/network/firewall/DNS/AdGuard/Tailscale configuration as a side effect of installer logic. Record original service behavior; a deliberately disabled service needs separate approved handling rather than forcing enable. Do not silently overwrite an existing configuration. Profile changes are separately reviewed and staged; reject any unapproved delta.

## Passive contract (decision needed before pilot)

No client kicks/denials, BTM (including solicited responses), active link/Beacon/target measurement or remote exchange. Explicit scalar options, empty MAC overrides, no active node_up_script; verify effective state rather than just UCI. r24 still performs hostapd notify_response, bss_mgmt_enable, and rrm_nr_set. These management effects require review and explicit acceptance; setting max_neighbor_reports=0 does not suppress the call. Absolute no hostapd writes is a stronger requirement and would need a separate candidate change. No radio claim from QEMU. See passive-profile lab issue comment 7601976626.

## Reuse and limits

Integrated Deploy #1 passed for signed QEMU recovery; Native Trust #1 raw truncated add modified world, and preflight mitigates the tested corrupt input but not arbitrary native APK failures. Local digest files are not independent trust anchors. The prototype does not establish general power-loss atomicity, actual external-writer exclusion, deadline linearization, crash recovery during native APK writes, or real Wi-Fi/SSH continuity. Do not auto-resume uncertain writes or mark success before checks. Production installer and physical trial are still pending. Do not reuse baseline installer or lab scripts on the real device. No direct physical execution in this document.
