# Direct encrypted signer — method acceptance

2026-12-11. Scope: operator-executed disposable-key lab; not production signing or physical deployment approval.

## Accepted evidence

- Frozen CI90 ZIP and both original APKs hash checks passed.
- Test script v2 SHA256: 4f133ff894d4b8e469e5b30bd43704b8e9d750a14bc1b68caf424faddd11c0f8.
- Alpine 3.23.8 aarch64, native Python 3.12.16, OpenSSL 3.5.10, APK-tools 3.0.9-r0.
- Fresh disposable RSA-3072 encrypted PKCS8 using production-equivalent AES-256-CBC, PBKDF2-HMAC-SHA256, 600000 iterations. Key integrity check passed.
- Direct interactive encrypted-key signing of copies of both frozen APKs succeeded. Positive trust and empty-trust negative controls passed for both. Extracted payload/modes and control dump equivalence passed.
- Disposable manifest signature and independently captured lab fingerprint check passed.
- Native OpenWrt 25.12.6 revision r33311-981c978eff, generic aarch64 guest, APK-tools 3.0.5: both signed packages verified with lab trust and were rejected with empty trust.
- Reported completion markers: ALPINE_ENCRYPTED_SIGNER_REAL_APKS=PASS, NATIVE_OPENWRT_TRUST=PASS, NO_PRODUCTION_KEY_OR_SIGNATURE; NO_INSTALLATION, DISPOSABLE_WORKSPACE_CLEANUP_ON_EXIT.

Select direct encrypted key loading by APK-tools and OpenSSL, with interactive passphrase. Do not pursue memfd reopening on Android or weaken platform security. No plaintext intermediate key file needed; this does not establish memory erasure or absence of swap traces. PRoot is not a security boundary. Cleanup marker reports intended exit cleanup, not independently verified forensic erasure.

## Remaining production gates

Custody and independent off-device recovery previously accepted. Actual production signing explicitly not authorized. Before requesting signing approval, review production ceremony to bind independently recorded public fingerprint, pin inputs, use fresh private output directory, keep original copies immutable, prevent accidental overwrite, accept no passphrase in arguments/logs/environment, expose only encrypted key to signer under local operator control, verify both signed packages and manifest independently, and preserve signed hashes/size evidence. No global APK trust changes or install. Revalidate final signed solver plans and resource peaks; complete native installer and rollback/watchdog integration. Physical RF, rescue access and deployment consent remain pending. No candidate code change, r25, merge or release.

Evidence based on operator console output; not direct access to Termux, production key or physical router.
