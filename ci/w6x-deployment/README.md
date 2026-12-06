# Reliability 0.1.0 — deployment gate 1

Based on approved Candidate 4, commit 26ea8b04511291970adc99d5c4ca49caad52cd9d. No daemon changes or version bump. Downloads the exact baseline and Candidate 4 artifacts by immutable IDs; checks ZIP digests and known baseline APK/ELF hashes. Requires retained artifacts.

SDK apk-tools 3.0.5 signs copies using an ephemeral RSA test key. No release key created, stored or uploaded. verify, index generation, wrong-key and truncation rejection tested. sign-local.sh supports an owner-controlled key; never commit or send the private key in chat. On-device mbedTLS verification is still required.

Real apk solver installs real ARM64 packages in disposable roots, with synthetic library packages and synthetic LuCI consumer of virtual usteer. No ARM64 runtime, package scripts, hooks, or service execution. Python journal fixture fsyncs state and simulates interruptions between operations, not SIGKILL during apk, reboot or actual power loss. No live installer or boot hook yet. Next gate: reviewed OpenWrt shell implementation, isolated clone of actual router APK database, owner-signed packages, and controlled live validation. Never use old baseline installer for r4. Official usteer backup remains secondary manual recovery. Do not automatically fall back to official when baseline rollback fails.

## Gate 2A — shared shell transaction engine

Real apk operations now run through tools/w6x/reliability-transaction.sh. The lab starts from the unsigned baseline, upgrades and rolls back with signed APKs, and tests actual SIGKILL at explicit safe checkpoints between operations. The shell engine uses atomic rename + sync, checks a pinned bundle manifest and backup hashes, requires an exact single-package plan, preserves UCI and rejects unrelated package drift and post-confirm config/world/init edits. Service operations are stubs, caller must provide exclusive locking, service health and persistent journal location. No live launcher or boot hook yet: these are deliberately held until the engine passes. Not a test of abrupt loss of power or mid-apk interruption. Never source this engine manually on the router.
