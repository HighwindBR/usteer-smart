# RC2 deployment preparation — BLOCKED

This is a laboratory preparation document, not an installation plan authorized for the physical W6x. The old baseline installer and baseline preflight scripts pin usteer-ng-0.0.1-r1 and earlier official usteer hashes: NEVER reuse them for RC2.10 (0.2.0-r21).

## Available read-only tools

tools/w6x/rc2-artifact-gate.py accepts only capture and verify. It reads an extracted CI build artifact directory, checks exactly one version-matched APK, the SHA256SUMS entry, expected source/build commit, fixed SDK feed pins, recorded source-tree SHA, ELF evidence and evidence-file hashes. In capture mode CI writes an unsigned RC2-LAB-MANIFEST.json. In verify mode the tool reloads that manifest and rejects unexpected changes. The optional --external-apk-sha256 must refer to the individual APK, not the ZIP, and come from a separately trusted channel.

CI automatically tests the gate against synthetic corrupt/symlinked/incorrect fixtures and records the manifest with the lab APK. A manifest generated alongside its own APK is NOT a signature or a provenance attestation. This tool has no install, network, SSH, UCI, service, package manager, rollback or router commands.

Manual verification of a separately downloaded and extracted artifact:

    python3 tools/w6x/rc2-artifact-gate.py verify /path/to/build-bundle --commit VERIFIED_SHA --version 0.2.0-r21 --external-apk-sha256 INDEPENDENT_APK_SHA256

This command checks archived data only. Its success is not authorization for deployment.

## Mandatory steps before any physical deployment

1. Reproduce the latest RC candidate's source, ASan/UBSan and private-ubus tests independently in WSL and compare the actual APK digest and SDK pins with CI. Confirm real upstream/legacy sender interoperability beyond synthetic fixtures.
2. Collect a NEW **read-only** W6x baseline: firmware exact build and architecture, installed usteer/usteer-ng packages, package keys, dependencies and apk world, LuCI app, init script/service state, hostapd r7, pending UCI changes, wireless interfaces and configured recovery access. Do not assume the baseline from the old scripts is current.
3. Establish signing/trust policy for the APK and rollback APK; identify independent expected digest for both and validate their contents and ABI. Never use allow-untrusted as a shortcut for production.
4. Build a disposable-root APK installation AND rollback simulation from the actual current package database, with no network, package scripts or live system changes. Assert exact changes and absence of unrelated removals.
5. Separately stage and review the UCI config without touching live state. For an initial one-router observation-only pilot, ensure disabled remote exchange, target-measurement requests and automatic steering actions; preserve existing settings unless explicit changes are approved.
6. Specify watchdog and rollback protections outside the SSH session. Simulate failure, loss of connectivity, lack of confirmation and restoration of package, binary, config, apk world, service enable state and hostapd functionality. Check LAN, Wi-Fi, DNS and SSH recovery.
7. Obtain fresh explicit authorization for any physical W6x change only after independent audit, signature verification, disposable-root simulation and hardware read-only inventory are accepted.

## Limitations

The CI is a laboratory x86 native suite + Cortex-A53 SDK cross-build. It does not prove physical wireless behavior, real hostapd notification semantics, long-run target resource usage, package signing or rollback readiness. A03 is live_best_effort offset paging, not a consistent snapshot. Remote AP announcements are not cryptographically authenticated: do not expose multi-AP exchange to untrusted networks.

This document intentionally contains no installation commands. The existing baseline installer is not an RC2 installer.

## RC2.12 synthetic APK transaction rehearsal (CI only)

The new test tools/w6x/rc2-sandbox-transaction.sh provisions a new disposable directory under /tmp, uses the exact pinned SDK host apk binary, installs a synthetic old usteer package and unrelated keeper marker, then installs the **actual** r21 APK and runs a scratch-root rollback to the synthetic old package. It logs simulated/actual package changes and checks restoration of synthetic binary, configuration, init script, apk world and unrelated package. All apk install operations specify --root on the disposable directory and --no-network --no-scripts --no-commit-hooks.

CRITICAL LIMITATION: the test uses --force-broken-world exclusively in the disposable test root because the synthetic APK database lacks real firmware dependencies. Therefore it **does not verify actual W6x dependency closure**, the exact installed old package scripts or real-world resolver behavior. This is a model-only smoke test, not a deployable installer, signature check, production rollback guarantee or authorization. A full independent test against the actual W6x package DB and real old/new APKs, with no forced dependency bypass, remains mandatory.

CI sandbox note: the root DB is created with APK --initdb --usermode (non-root runner). This is a test fixture capability, not an appliance installation procedure.

## RC2.12.3 — synthetic dependency closure, no forced resolver bypass

Previous sandbox run 47738528324 demonstrated that forcing a broken world in an incomplete synthetic database can remove the old package without installing the new APK. This is not a safe upgrade plan and CI correctly failed. The revised scratch-root fixture explicitly supplies six synthetic prerequisite APKs with the exact names declared in the real candidate metadata and removes --force-broken-world entirely. Now the actual apk solver must accept the package replacement and inverse transaction. These dummy prerequisite files DO NOT contain usable libraries; the test still does not validate genuine W6x ABI/dependency versions and cannot substitute for a cloned device package DB or release signing.

## RC2.12.4 — versioned provider vs. negative world constraint

The previous scratch-root plan in CI run 47739127085 failed before installing anything because the new candidate provides the versioned virtual name usteer=0.2.0-r21. Adding !usteer to the same world excludes *all* providers, including the candidate. This invalidates the old baseline installer's assumption that '!usteer' is safe for this package. The fixture now asks APK to add the real candidate file directly while keeping the existing usteer world constraint. Under versioned provide semantics the solver is expected to replace only the synthetic old usteer. Explicitly require exactly one purge and one install in the simulated plan, check the package set after actual scratch install, then simulate/perform rollback via old APK plus !usteer-ng (the actual distinct package name). This is only accepted if the CI solver verifies both directions. The base installer remains not authorized for RC2 deployment.

## RC2.12.5 — explicit non-atomic scratch transaction

Run 47739730570 demonstrated a new structural blocker: the old package installed from a synthetic local file remains pinned in world by its package identity hash, so the new versioned virtual provider cannot replace it with a single apk add. The test no longer assumes an atomic one-command swap. It rehearses apk del of old, apk add of real candidate, apk del of candidate, apk add of synthetic old, each with --simulate and exact expected single-package action. It checks the intermediate seven-package state, final eight-package state, and restores synthetic binary/UCI/init/world and unrelated marker. This **introduces a non-atomic gap in the model**, which makes it unsuitable as a deployable procedure. Only a proven, separately guarded watchdog and independently rehearsed real-state rollback could make a production migration acceptable. No real router actions or genuine ABI validation.

## RC2.13 — controlled child crash at three APK transition boundaries

Based on successfully completed workflow #31 (47740528724), extend the existing pinned SDK APK scratch-root rehearsal. Three child worker scenarios send SIGKILL to their own child process immediately after (a) removing the synthetic old usteer, (b) installing the real candidate, and (c) removing the candidate before old restoration. The surviving parent coordinator uses the actual isolated apk package set, not the worker's checkpoint text, to choose whether to remove the candidate and reinstall the synthetic baseline. The test asserts each of six synthetic dependencies and unrelated keeper remained, restores synthetic binary/config/init/world, and checks repeat recovery is idempotent. A deliberately modified configuration backup must cause a fail-closed rejection *before* modifying package state. Logs and state snapshots are uploaded with the build.

**Security boundaries:** no real hardware access, no persistent service or reboot, no actual power failure, no independently restarted watchdog or automatic Wi-Fi recovery. The parent coordinator and backup live in the same temporary CI filesystem; this does **not** prove durability under loss of power, power-cycle, flash write failure or network disconnection. The old APK and all dependency libraries are synthetic; the candidate is the real compiled APK. No device install is authorized. The conservative production recovery design and independent WSL audit remain blocked.

## RC2.14 — persistent watchdog decision, not an autonomous recovery executor

A standalone Python process now tracks a pending candidate decision in a fsynced, atomically replaced JSON journal protected by an advisory lock. Its timeout uses Linux CLOCK_BOOTTIME with boot-ID mismatch triggering rollback_required. Only an appropriate token can confirm before expiry; corrupted journals, unsafe paths, symlinks and late confirmations fail closed. Separate-process unit tests validate persistence, restart, token failure and timeout.

During CI, a worker is killed after removal of the synthetic original package while a different Python watchdog process is running. The watchdog persists rollback_required after the deadline. An independent invocation then re-reads that journal; **the surviving test harness**, not the watchdog, performs the previously validated scratch-root package restoration and compares the baseline. Confirmation in a separate test prevents rollback decisions. No actual power cycle, persistent storage guarantee, long-lived service, network health, physical package database, independent recovery executor, or device rollout has been validated. The RC2 installation gate remains closed.

## RC2.15 — separately executing recovery actor (lab-only)

After successful workflow #33 (47792957744), a separate Python executable `tools/w6x/rc2-lab-recovery.py` now observes the supervisor's persistent journal and autonomously restores the synthetic baseline inside a private CI scratch root using the OpenWrt SDK host APK client. The actor refuses root execution and paths outside a private /tmp/tmp.* directory. It checks SHA-256 of the synthetic old and real new APKs and four saved files; it accepts only exact package sets consisting of six synthetic ABI-stub dependencies, the unrelated keeper and at most one old/new usteer. On rollback_required, it removes the candidate if necessary, restores synthetic old, restores original UCI/init/world, checks the saved binary and the exact package inventory. It serializes executor instances using a local lock. A confirmed journal triggers no mutation.

The build-stage CI kills a separate installer worker after the old package has been removed while the new actor is independently watching. Unlike RC2.14, **the actor itself** restores the APK and files with no call to the harness's rollback function. Repeated invocation is checked for idempotency, and tampered backup evidence must be refused before package mutation, followed by a successful retry after the original evidence is restored. The actor itself is not a persistent init service and cannot survive real power loss, and the RC2.14 journal is not cryptographically authenticated. Old package and six ABI dependencies are synthetic; --allow-untrusted is constrained to the scratch root. This is NOT a production updater or a physical W6x rollback guarantee. Independent WSL audit, genuine target APK database, signature and real failover remain blocked.

## RC2.16 — crash/restart of autonomous actor and HMAC-sealed lab journal

After RC2.15 workflow 47795318245 passed both jobs, add controlled SIGKILL fault injection in the standalone non-root scratch-root actor at two stable boundaries: immediately after the real candidate APK is removed and immediately after the synthetic baseline APK has been installed but before its original config/world are restored. Each terminated actor leaves the actual disposable APK database in a different partially restored state; a newly launched actor must read the SAME sealed rollback_required journal and resume from observed state, producing byte-identical old binary/config/init/world and package inventory. Injected termination can occur only after a complete apk transaction, not halfway through a package-manager database write.

Also upgrade the lab journal to v2 HMAC-SHA256: arm/check/watch/confirm now require a separate private 32+-byte seal-key file. A canonical JSON MAC is validated on every reload, under the existing flock; a forged, otherwise well-formed confirmed state must fail closed without modifying packages. The actor receives the seal-key file and invokes the supervisor to check the journal. Unit tests cover wrong seal key and valid-looking malicious state/deadline mutations, plus a simulated earlier boot identity with a correctly re-sealed fixture. This guards against accidental or unauthorized journal-only modification, not malicious code running with access to the same user's key; no hardware-backed key or rollback replay resistance. Neither this lab kill test nor fsync on tmpfs proves recovery after abrupt power loss or real flash corruption. No genuine old APK, real library ABI, physical W6x, trusted signing, init-service integration, network availability or hostapd validation. Release gate remains BLOCKED.

## RC2.17 — ABI consistency and manual read-only target inventory (NOT executed)

Real RC2.16 APK evidence shows six direct APK dependencies and seven needed ELF SONAMEs, including libgcc_s.so.1. The PINNED OpenWrt toolchain recipe (64900e756efa667774214f9c6b17c113222e01f7, package/libs/toolchain/Makefile) declares libc depending on libgcc, so libgcc1 is expected transitively. This **does not verify that W6x actually contains the correct libraries**.

Add tools/w6x/rc2-abi-gate.py and eight offline unit fixtures, failing if a known direct APK dependency, required ELF SONAME, pinned source version, interpreter, architecture or derived report is changed. The SDK now captures and verifies RC2-ABI-REPORT.json before the signed-untrusted lab artifact manifest is generated; the report digest is included in that manifest. CI success validates only consistency of build outputs, not installed library ABI, signature provenance, or rollback APK.

Add tools/w6x/rc2-inventory-readonly.sh as an optional future manual diagnostic. It uses only query, hash and process-status commands and prints only filtered package/version names, OpenWrt target release, daemon/config **hashes not file contents**, service/ubus presence, disk/RAM availability and kernel identifiers. It deliberately omits full UCI settings, private keys, WAN IPs, SSIDs, BSSIDs, MACs, client inventories, passwords and credentials. The script does not upload anything, open a socket, change the package database, restart Wi-Fi, or install software. CI runs sh -n on the script **but does not execute it on any device**.

Before real installation, compare actual target package versions (especially libgcc1 and libubox/libubus ABI), firmware build ID and package database to pinned SDK, inspect authentic original APK and signatures, validate in independently reproduced WSL lab, and design a safe rollback under physical reboot/power failure. User must explicitly authorize any physical target interaction. Deployment gate remains BLOCKED.

## RC2.18 — actual same-name version migration with modelled world identity

Read-only target inspection found installed usteer-ng-0.0.1-r1, six direct named ABI dependencies, all seven needed .so files, zero pending UCI edits, and a reverse requirement from luci-app-usteer. The target world contains both 'usteer' and 'usteer-ng><IDENTITY' constraints. The >< operator pins a local APK's specific identity: it does not mean a greater-than version comparison.

RC2.18 rebuilds baseline 0.0.1-r1 from pinned historical commit 081a655bbcb97964481c593eb461ece6e7823e1e in the same OpenWrt 25.12.6 SDK, and compares its daemon SHA-256 to the live read-only binary hash 9cae5d8dcc9e06f5330732c78a73f077363386c8852fcd8a4db70919705561ec. The reference APK generated by CI might have a different identity hash or signature from the APK actually on the router, even if its ELF is identical.

In a completely disposable APK root, the script stages real-source old/new APKs, synthetic ABI dependency packages, a synthetic LuCI virtual-usteer dependent, a hash-pinned old usteer-ng constraint and a virtual usteer world constraint. The solver's simulated update determines whether a same-name update is permitted. A solver refusal is recorded explicitly as BLOCKED without touching the scratch package database; an accepted plan may only change usteer-ng. Any accepted update is installed and a downgrade attempted, restoring old binary, config and world exactly. This is NOT a cloned physical device database. Trust keys, signed original APK, independent WSL reproduction and a power-loss-tested recovery remain outstanding. No physical installation authorized.

### RC2.18.1 — distinguish staging ELF from packaged/installed ELF

Run #41 (47812887706) failed the initial intermediate .pkgdir/usteer-ng/sbin/usteerd hash gate (902755a3...), but **the rebuilt reference APK SHA-256 was identical to the original baseline installer pinned APK checksum bfb4a9e64ae769dad1ca0ba934eacc128a860528294e4e5a1b472ea59131549c**. This is positive provenance consistency with the earlier baseline, not a new device download. Update the test to check the reference APK digest, then install that file into the isolated scratch root and compare the resulting installed /sbin/usteerd hash with the actual read-only W6x value 9cae5d8dcc9e06f5330732c78a73f077363386c8852fcd8a4db70919705561ec. Never substitute a build intermediate for the installed payload in baseline comparisons. Device installation remains blocked.

## RC2.18.2 — restore original world after successful same-name update/downgrade

Workflow #42 (47813751292) confirmed that a genuine old-source 0.0.1-r1 APK with the original pinned SHA produces the exact installed W6x ELF SHA-256. A single APK operation updates the package in the private root (0.0.1-r1 -> 0.2.0-r21) and a single operation downgrades it back. Both retained the synthetic LuCI dependent and the same exact eight-package inventory; binary and configuration restored. The previous strict world-byte comparison caught a difference on line eight. Before accepting the lab migration, record entire private world snapshots before, after upgrade and after downgrade. If only ordering differs, preserve sorted constraint-set equality and explicitly restore the saved original world bytes in the scratch root; if constraints differ, record BLOCKED, never silently normalize or claim a perfect rollback. This is still an incomplete replica of the actual target package DB and Lua runtime.

## Audit-corrected r22 gate (pending validation)

r21 at 989902e is blocked by independent audit A1; do not use its APK. New candidate version 0.2.0-r22 includes A1-A4 corrections. Current artifact gate requires apk-payload-modes.txt and exact 0755 init/daemon, 0644 config evidence; older archived manifests should be inspected with the corresponding historical source, not silently accepted as current. Repeat native integration, SDK cross-build, same-name transaction and independent digest verification at exact r22 commit. Next independent gate: isolated booted OpenWrt 25.12.6 with real dependencies and hooks enabled; verify procd/ubus process status, UCI effective reload, enable/start/restart/stop/reboot, upgrade and downgrade to original r1 with service functioning, and rollback restores package/config/world/service. Architecture-matched VM package is not the Filogic artifact unless actual matching ABI is used. No bridge to physical LAN, no W6x access, no signing or physical installation authorization. RF and actual target dependency closure remain blocked.
