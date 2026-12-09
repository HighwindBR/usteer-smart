# A6 guest-only preload diagnostic (r24)

**Scope:** isolated offline OpenWrt 25.12.6 ARM64 QEMU guest only. Do **not** run on W6x, production LAN, or an RF-enabled environment. Not part of the APK or PR #4; this branch is a **test harness**, not a new usteer-smart candidate.

## Why this exists

Independent r24 audit proved native A6 RED/GREEN and original r24 service lifecycle in a real OpenWrt VM, but the guest-only wrapper attempt immediately after console login failed before a live daemon/RPC OOM test. The log shows boot initialization was still underway. The exact cause is **not proven**: possible boot race, wrapper/loader, procd lifecycle or another precondition. The previous harness then probed \`/proc//maps\`, losing the diagnostic cause.

This harness requires the original r24 APK with SHA256 \`3888e35fe39da151db6f45066afd9c1175163fb73fd798838cb1bf72aec8cd66\` already installed and its original service running in an isolated guest. It waits for >=40 seconds uptime **and** a working daemon/ubus before altering the service. The uptime threshold is a conservative guest-specific heuristic, not a universal substitute for S95. Capture the S95 marker as a separate boot gate.

## Preparation (outside the guest)

Compile \`a6_guest_inject.c\` into \`a6_guest_inject.so\` with the same pinned OpenWrt SDK cross compiler / musl ABI as the r24 APK. Compile with \`-shared -fPIC -O2 -Wall -Wextra\` and ensure \`-ldl\` resolution where required; record the exact compiler and output SHA256. The library is *test-only* and replaces select allocator symbols in the running process via \`LD_PRELOAD\`; it is not a general-purpose allocator. Its \`__calloc_a\` hook supports the known one-pair call shape only. Do not use this library in normal operations.

Copy \`guest-probe.sh\`, \`usteerd-wrapper.sh\`, and the compiled \`a6_guest_inject.so\` to an ext4 payload mounted **read-only** as \`/mnt/lab\` inside the guest. Give both scripts mode 0755. Use the prior auditor's QEMU serial harness with \`-nic none\`, disposable overlay, and separate serial log. Do not use hard-coded local machine paths in reusable scripts.

## Staged runbook (new disposable guest)

Execute the phases one by one from the guest's serial shell, keeping all raw logs:

1. \`sh /mnt/lab/guest-probe.sh baseline\`: ensure the originally installed service, with native procd/ubus, is alive and the guest has settled. If BLOCKED, capture service state; do not inject OOM.
2. \`sh /mnt/lab/guest-probe.sh smoke\`: verify the \`LD_PRELOAD\` library really executes its constructor in a harmless \`/bin/true\` process. Observe \`/tmp/a6-loader-trace\`.
3. \`sh /mnt/lab/guest-probe.sh direct\`: stop the original service, launch **unmodified** \`/sbin/usteerd -c\` with the preload in the foreground/background shell, verify private ubus, PID, \`/proc/PID/maps\` and constructor, then restore the original service. If this fails, **do not switch to procd**.
4. \`sh /mnt/lab/guest-probe.sh procd\`: make a **guest-only** backup and init PROG substitution, restart using native procd, check PID/maps/logs. The wrapper bypasses preload for preflight \`-C\`, but enables it for actual managed \`-c\`.
5. \`sh /mnt/lab/guest-probe.sh rpc\`: one deterministic real \`update_config\` allocation failure (SSID \`blob_memdup\`). Require a nonzero RPC status, proof of the exact intended failed allocation, unchanged complete effective config and PID, and successful retry without OOM.
6. \`sh /mnt/lab/guest-probe.sh restore\`: restore original init script in the guest. Discard the entire overlay afterward.

Log sources: \`/tmp/a6-loader-trace\`, \`/tmp/a6-wrapper.log\`, \`/tmp/a6-daemon.stderr\`, \`/tmp/a6-direct.stderr\`, \`/tmp/a6-trace\`, \`ubus call service list\`, \`logread\`, \`dmesg\`, serial output. Each phase reports PASS or BLOCKED with a diagnostic dump, **not an unsupported A6 PASS**. The diagnostic \`direct\` phase is a controlled service replacement entirely inside the isolated guest, not a production action.

## Acceptance and limitations

A PASS on the one RPC case only closes that **one** operational path. Extend to the other symbols/ordinals and managed startup OOM after the smoke and procd stages are stable. Confirm that the intended allocation actually failed and compare complete profile, service state and recovery. If preload is blocked by dynamic loader, ABI, symbol visibility or wrapper behavior, record the exact evidence and leave issue #6 BLOCKED; native tests cannot be substituted. Do not modify or repackage r24, merge PR #4, create a release, or touch the W6x.

## Instrumentation self-test CI (host only)

The lab branch workflow builds host-only synthetic dynamic target symbols and exercises the *same* `LD_PRELOAD` library on x86_64. It verifies constructor execution, one-shot failures in `blob_memdup`, `strdup`, `__calloc_a`, and `calloc`, separate arm-token counter reset, second-call failures and subsequent successes. The test does **not** run the r24 daemon, does **not** use OpenWrt procd or ubus, and is not evidence of guest A6 acceptance. The `/tmp/a6-arm` protocol now requires a third unique arm identifier, as in `blob_memdup 1 rpc-1234`; the guest probe script supplies it. See CI log for exact trace.

## CI #15 operational result and extended r24 A6 gate

[CI #15](https://github.com/HighwindBR/usteer-smart/actions/runs/48386814642) executed the original sha-verified r24 APK in a QEMU Cortex-A53 OpenWrt 25.12.6 guest with `-nic none`, and installed the original package via APK using a **disposable guest-only** Cortex-A53/Generic architecture overlay (aarch64_generic unchanged in original base image). It passed install, reboot, the post-S95 marker after 37 seconds, service readiness, preload smoke, direct original daemon with PID, procd-managed original daemon with PID 3017 and `/proc/PID/maps`, one deliberately failed `blob_memdup` during a real `update_config`, unchanged effective JSON and PID, successful retry and restoration of original guest init. ZIP sha256: `daed33fdd59831380732230ee9097afd68cfec7bc262056d7a96c813c091a49f`. This was **one operational A6 path, not universal OOM acceptance**.

The extended CI now tests first and second `blob_memdup` failures in both `set_config` and `update_config`, records raw failure trace and caller ELF module, proves unchanged full effective JSON/PID plus successful retry, and exercises one separate managed-start `-c` OOM case with fail-closed and recovery. The default minimal guest-only hook still **does not interpose calloc, strdup or variadic __calloc_a**, which remain natively regression-tested but have no independent operational guest OOM claim. Never transfer this lab wrapper to physical W6x or merge the test branch into the production PR.
