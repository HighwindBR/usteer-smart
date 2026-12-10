# W6x r24 — offline target readiness (LAB ONLY, BLOCKED)

This subtree is separate from frozen production commit
35c9543293e2bd028c979664d9f889d96fbff8b8. It authorizes no physical
W6x connection or modification.

Tracking issue: https://github.com/HighwindBR/usteer-smart/issues/8
Production PR #4 remains draft, unmerged:
https://github.com/HighwindBR/usteer-smart/pull/4

## Proven and unproven

The original OpenWrt 25.12.6 mediatek/filogic CI #90 APK
usteer-ng-0.2.0-r24.apk (SHA256
3888e35fe39da151db6f45066afd9c1175163fb73fd798838cb1bf72aec8cd66)
was independently reproduced. A5/A6 passed their defined native and isolated
ARM64 QEMU guest tests. QEMU has no W6x radios, hostapd state, flash,
installed APK DB, keys or physical recovery path.

Six declared APK dependencies: libblobmsg-json20260213, libc, libjson-c5,
libnl-tiny1, libubox20260213, libubus20251202. A seventh SONAME
libgcc_s.so.1 is transitively expected from libgcc1. Candidate ELF/metadata
verification does not verify the actual target libraries.

The APK has post-install, pre-deinstall and post-upgrade scripts and an
/etc/config/usteer conffile. Future rollback must account for all package
hooks, world constraints, unchanged LuCI reverse dependencies, config,
service enable state and external recovery.

The CI #90 scratch-root upgrade r1 -> r24 -> r1 passed with synthetic
libraries, a synthetic LuCI dependent and an authentic-source baseline APK
(0.0.1-r1 SHA256
bfb4a9e64ae769dad1ca0ba934eacc128a860528294e4e5a1b472ea59131549c).
The normalized world constraint set was restored; the test root was NOT
cloned from the physical W6x. The target must not use allow-untrusted,
force-broken-world or an assumed service restart/rollback procedure.

## Read-only verifier

Obtain and extract the original GitHub CI #90 build artifact named
w6x-telemetry-candidate-25.12.6, then run from this lab branch:

    python3 ci/w6x-r24-readiness/check.py /path/to/extracted-ci90

It checks source commit/tree, exact APK and baseline SHA256, metadata, all
manifest-listed hash values, six direct dependencies, seven needed SONAMEs,
APK hook evidence, synthetic transaction plans and restored synthetic world
constraints. It does not invoke shell, git, APK, network, SSH or router APIs.

An already available, privacy-safe inventory can optionally be inspected:

    python3 ci/w6x-r24-readiness/check.py /path/to/extracted-ci90 \
      --inventory /path/to/readonly-inventory.txt

The existing tools/w6x/rc2-inventory-readonly.sh is the inventory schema
and privacy filter: it prints firmware identifiers, installed package labels,
configuration hashes (NOT content), service status and resource headroom,
NOT credentials, SSID, MACs, WAN IP, serial numbers, secret config or
complete target package DB. Do not execute it on the actual W6x without
fresh explicit user approval. A provided text file is NOT an attested W6x
capture. Even matching architecture remains unverified target evidence.

The assessment output MUST state candidate.status=PASS only when artifact
bytes match. It must ALWAYS state release_status=BLOCKED,
installation_authorized=false, physical_router_accessed=false. CI verifies
that tampered signatures/manifest/APK/synthetic rollback/world data fail
closed; it does not itself verify a digital signature or prove runtime ABI.

## Gates to clear only with independent actual target evidence

1. Fresh authorized read-only identification of firmware, architecture,
   installed SONAME providers, old usteer-ng package, current APK world,
   luci-app-usteer reverse dependencies, init/service, usable overlay and
   alternate management. No SSIDs, passwords, user identifiers or keys.
2. A separately approved **offline clone** of the current target APK
   metadata/database and authentic trusted old/new packages. Test exact
   solver plans, signed/trusted origins, hooks, LuCI preservation and
   restart/downgrade/rollback **without** bypass or unrelated removals.
3. Strict passive/observation-only hostapd/radio contract and native
   transition logic (open issues #3 and #2). Verify no BTM transmissions,
   client kicks, probe/association denial, automatic Beacon/link/target
   measurement requests or remote peer exchange under the agreed profile.
4. Independent, fail-closed rollback actor/watchdog outside SSH, with
   network drop, init failure, reboot, package failure and rescue access
   tested on suitable hardware before any physical upgrade. Preserve
   original config, world, LuCI, firewall, Tailscale, DNS and AdGuard.
5. Explicit user signoff on each physical action. PR #4 remains draft,
   with no merge, release, package, firmware or Wi-Fi changes.

The branch CI only reads historical GitHub CI #90 artifacts on an isolated
runner and runs offline regression tests. If the artifact expires, CI must
fail closed rather than trust an alternative APK or invented digest.


## V2 targeted W6x inventory — safe to review, not automatically authorized

The lab branch provides
ci/w6x-r24-readiness/w6x-inventory-v2.sh. Its sole supported purpose is a
**manual, explicitly authorized read-only** collection on the W6x itself.
It NEVER installs packages, runs apk update, changes UCI/hostapd, restarts
services, writes configuration or exports the complete APK DB. Do not run
it on the router without explicit user approval. Running it may reveal
package names/versions, very limited `usteer[-ng]`/LuCI world constraints
and SHA256 hashes of nonsecretly displayed configurations; carefully review
the resulting text before sharing it.

V2 is more useful than the original RC2.17 V1 because it reports:

- Firmware/kernel and primary APK architecture (identity, not attestation).
- Names+versions of only relevant installed packages, including virtual
  usteer, LuCI, seven SONAME/ABI-provider families and wpad/hostapd.
- Only the world-file constraints whose package names are `usteer`,
  `usteer-ng` or `luci-app-usteer` (including negative world
  constraints such as `!usteer`); never a full world dump.
- Path presence of the seven candidate ELF SONAMEs in /lib and /usr/lib;
  this is **not** symbol ABI inspection or package ownership proof.
- SHA256 hashes of the daemon binary, init script, UCI config, Wi-Fi config
  and world, rather than any values from those files.
- Available overlay/RAM and service state only; does not expose SSID, MAC,
  WAN IP, device serial or credentials.

The same offline checker accepts either V1 or V2 using the --inventory
option. It rejects unknown/sensitive keys, duplicate/unsupported SONAMEs,
invalid package/world characters, and any attempted authority claim.
A complete target database copy and any actual release/readiness verdict
remain explicitly BLOCKED.

Workflow CI tests use **synthetic V2 text only**, never a router or live
wireless traffic, and must retain a pass for `sh -n` on the
script.

## Actual W6x 2026-12-10 inventory — content-identity pin identified

A fresh user-executed Termux SSH collection returned OpenWrt 25.12.6,
mediatek/filogic, aarch64_cortex-a53, kernel 6.12.112 and installed
usteer-ng 0.0.1-r1 + luci-app-usteer. Six direct candidate dependency
package names and seven canonical ELF SONAME paths appeared; these are
**name/path observations only**, not proof of dynamic ABI, trust/signature,
solver compatibility or future physical rollback. Available RAM/overlay
remain outside readiness acceptance without target load tests.

Crucial discovery: the real world has **two independent entries**, a bare
virtual `usteer` constraint and `usteer-ng><Q1…=` content-identity pin.
That pinned identity exactly matches the reconstructed authentic-source
0.0.1-r1 package in the original CI #90 synthetic world (public artifact).
LuCI is **bare name constrained** on the actual target, rather than the
hash-pinned synthetic LuCI fixture used in CI #90. This divergence requires
strict cloned-world solver tests before installation. Do not replace the
`><` operator with a version comparator or delete the world constraint.
The v2 parser and shell allowlist now handle a canonical base64 content pin
including `+` and `/`; malformed pins must still fail closed. No router
commands ran in GitHub Actions; test data are synthetic.

The user-collected inventory itself was not committed to GitHub: only a
schema/fixture and **non-sensitive** summary were added. `/etc/apk/world`
has **not** been changed. Issue #8 remains blocked; PR #4 stays DRAFT.


## Package-hook lifecycle audit — high priority, offline only

Original CI #90 APK metadata contains three **standard OpenWrt** controls:
`post-install`, `pre-deinstall`, `post-upgrade`. They delegate to
`default_postinst`/`default_prerm` in the firmware base-files functions.sh.
These are **not inert**: the pinned OpenWrt release base-files source
(commit `64900e756efa667774214f9c6b17c113222e01f7`)
contains live-root paths that stop or start each packaged init service
and may disable/enable service symlinks depending on `PKG_UPGRADE`.
See the exact source at:
https://github.com/openwrt/openwrt/blob/64900e756efa667774214f9c6b17c113222e01f7/package/base-files/files/lib/functions.sh

A successful **solver-only** or `--no-scripts --no-commit-hooks` scratch
upgrade therefore does NOT guarantee functional service restoration,
correct UCI/profile startup, SSH continuity, boot reliability or absence
of hostapd side effects. The fact that usteer-ng's install and upgrade
hooks have no extra user-defined commands does NOT mean a live package
transaction is side-effect-free.

New lab-only script:
`ci/w6x-r24-readiness/audit_package_hooks.py`.
Its CI downloads the original pinned CI #90 candidate, the exact
revision of OpenWrt base-files functions.sh, and the checksum-pinned
OpenWrt mediatek/filogic SDK host `apk`. It extracts the
original candidate payload into temporary directories and checks the
**actual package-generated init file list**. It then executes only the
three exact audited APK control scripts with `IPKG_INSTROOT` set to
a nonempty temporary directory, and a fake `rc.common` that merely
logs `enable`/`disable`. The live path (empty
`IPKG_INSTROOT`) is intentionally NEVER executed. Mutation tests reject
changed scripts, missing init filelist, altered base-files semantics,
missing candidate reference or symlinked payload.

Expected outputs: isolated hook actions PASS, original candidate hash PASS,
service side effects **possible on a live target**, and release BLOCKED.
Any real W6x upgrade must be performed only with an explicitly approved
service-staging/rollback design protected independently of the SSH
session, retaining original package, config, world constraints, LuCI
dependency, previous service enable state, hostapd readiness and
management access. This audit does not validate package signatures,
actual router trust keys, physical service stop/start or RF effects.
No actual W6x package action is authorized.


## Script-enabled APK transaction (additional scratch-only gate)

The earlier same-name r1→r24→r1 solver rehearsal explicitly passed
`--no-scripts`. Package scripts are not innocuous. A second
independent lab script
`ci/w6x-r24-readiness/rc218-scripted-apk-transaction-lab.sh`
recreates the **same** disposable world but removes `--no-scripts`
and seeds a deliberately **fake rc.common**. It uses the original pinned
APK executable, original candidate/reference bytes, verified OpenWrt
base-files functions.sh and a scratch-only package DB with six synthetic
libraries and synthetic LuCI. It refuses to run as root or when the CI
runner itself has OpenWrt's live functions/init, and never invokes the
actual daemon or any physical network. All effects are limited to
a runner's private /tmp directory with a nonempty IPKG_INSTROOT.

Record the exact package-manager hook callback sequence during seed,
r1→r24 upgrade and r24→r1 rollback, checking intact original binary,
config, normalized world constraint set, LuCI and unrelated packages.
Unlike direct hook invocation, this gate detects whether the actual
SDK apk dispatches the scripts with expected root context and ordering.
Even a PASS remains entirely **synthetic**, with no proof of real on-router
conffile migration, default UCI validity, RF behavior, signed package
trust, rollback persistence on power loss or rescue when SSH disappears.
No physical W6x writes are authorized.
