# Production signing ceremony review — NOT AUTHORIZED

2026-12-11. Direct encrypted key method accepted on both frozen APKs using disposable key. Production custody accepted separately. No signing operation may be inferred from either result.

## Required sequence for future explicit approval

1. Operator verifies independently held DER SPKI fingerprint and key custody/backup. Confirm passphrase recovery and cleanup of intermediate copies. No key or passphrase in chat, GitHub, CI, environment, arguments or logs.
2. Pin CI90 ZIP and both original package hashes to frozen verify_manifest.py constants and artifact evidence. Verify exact bytes before copying; reject symlinks, unexpected layout and stale/mismatched input. Keep original copies unchanged.
3. Prepare new private output directory, refuse existing destination; no silent replacement or partial success receipt. Only encrypted key accessible to local signer; no plaintext intermediate. PRoot is not a security boundary.
4. Obtain explicit production signing authorization for the two pinned APKs and manifest only. No installation, merge, release, global trust or router operations implied.
5. In local Alpine, use direct encrypted PKCS8 loading via interactive passphrase; sign verified copies only. Create schema-1 manifest using pinned commit, tree, arch, package names and original/signed digests. Sign manifest with same production identity. Independently verify fingerprint and manifest; verify both signed APKs with separate trusted public-key directory and empty/wrong trust negative control. Confirm payload/modes and metadata/hook equivalence with approved tool, excluding only signature annotations.
6. Verify native OpenWrt 3.0.5 trust and final signed solver plans on existing disposable root. Preserve final public hashes and size evidence; no private target hashes or raw inventory in repository. No --allow-untrusted in solver/installation or signed verification. Keep signed bundle private until separate publication approval.
7. Complete storage accounting and production installer testing. Explicit physical pilot authorization still required.

This is a review checklist, not an implemented production signer. It cannot be used as evidence of final signed bundle acceptance.

## G3 follow-up

Transition model tests cover migration checkpoints before upgrade, expiry and boot identity, refusal to replay uncertain operations, and terminal state exclusion. This is a pure model; event-specific proof is an abstract input, not an approval mechanism. Native UCI fixture lab must exercise disposable unique package name, isolated configuration/delta paths, original byte snapshot, intended six changes, unrelated scalar/list preservation, pending delta and override refusal, unexpected candidate change detection and byte-identical restore. Native execution remains pending; no live configuration or services should be accessed. Then integrate explicit original and candidate expectations into production backup/stage, native hooks, durable journal and supervised watchdog with separate recovery and confirmation claims.
