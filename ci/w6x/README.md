# W6x reference build — experimental

This branch preserves upstream master commit `081a655bbcb97964481c593eb461ece6e7823e1e` as its immutable C source baseline. No steering logic has been changed. The separate SDK recipe is a laboratory packaging experiment, not an upstream release. The version 0.0.1-r1 is a local identifier, not a claim about the upstream release tag.

## Target

OpenWrt 25.12.6 / r33311-981c978eff / mediatek/filogic / aarch64_cortex-a53. The router's APK architecture is aarch64. The official SDK archive and feeds manifest are hash-pinned in the build script. The packages feed is checked against the official commit. Source is taken from the pinned Git tree, with a recorded archive digest; no moving upstream tag is used. Host runner and apt packages are not fully pinned, so byte-for-byte reproducibility remains to be demonstrated.

## Run

GitHub Actions: W6x baseline (OpenWrt 25.12.6). The workflow runs on pushes changing CI files on this branch. Fork workflows may need enabling. The workflow can also be dispatched after it is registered on the default branch. Locally, run `bash ci/w6x/build-baseline.sh` on a Linux x86_64 host with the SDK prerequisites.

## Acceptance gates

- Build succeeds; a single APK is generated and its digest recorded.
- ELF header, musl interpreter, and needed shared libraries are inspected.
- APK metadata, dependencies and package lifecycle scripts must be verified against the router before installation.
- Verify replacement of official usteer and continued compatibility with luci-app-usteer, signature trust, preserved UCI configuration and rollback.
- Keep aggressiveness=1, disable coercive policies, and verify effective configuration before enabling the new daemon.
- No hardware or simulated wireless validation is claimed by this workflow.
- Do not install the lab APK on the router yet. Hashes are evidence, not a substitute for signing or package trust.

## Subsequent work

Compare master with development, then test list preservation in partial update_config, RCPI/RSNI normalization with synthetic fixtures (including ambiguous RSNI=0), and conservative per-device BTM behavior. Use sanitized fixtures without real client MACs, IPs, SSIDs or logs. Add a measurement-aware observer before enabling any new steering policy. Keep source patches separate from CI packaging changes.
