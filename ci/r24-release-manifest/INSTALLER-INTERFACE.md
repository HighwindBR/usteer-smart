# Unified r24 installer interface — initial offline consolidation

Run `python3 ci/r24-release-manifest/installer.py --help` on an unprivileged administration host. This is not a deployable target installer.

- check ARTIFACT BUNDLE --expected-fingerprint FP --sdk-apk APK: reuses accepted offline check; OFFLINE_CHECKED does not mean target CHECKED.
- stage ARTIFACT BUNDLE DESTINATION with the same options: reuses private host staging; HOST_STAGED is not target STAGED.
- status ARTIFACT DESTINATION with the same options: rechecks receipt, owner/modes, hashes, original artifact and signed bundle against independently supplied fingerprint; no target connection.
- apply / confirm / recover: explicit nonzero refusal until production gates are accepted. No flag, environment variable, local receipt or synthetic inventory can authorize a physical mutation.

Exit 0: successful offline operation only; 1: failed offline operation; 2: invalid invocation; 3: blocked mutation.

The native guest worker/journal/staging from 785983c remain intact and lab-only; do not run them on a W6x. A subsequent integration must bind the independently verified manifest to exact target staged bytes and incorporate actual target closure, storage budget, approved passive profile and local recovery path before exposing target operations. No re-signing of production APKs, merge, release, physical access or r25.

The targeted CI reuses real CI90 artifacts and disposable signing setup; it tests actual CLI check/stage/status, local receipt tamper rejection, independent fingerprint and blocked mutation verbs. It does not replay the 23-phase native matrix.
