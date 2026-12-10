# Autonomous recovery proof of concept — no NIC QEMU only

Reuses original unsigned hash-pinned APKs, pinned ARM64 guest. Procd-managed worker is copied to guest disk, armed before upgrade, restores r1 after timeout or boot-ID change, without a console-issued downgrade. Both scenarios require actual completed transaction marker; no concurrent apk and no mid-write kill. Checks exact config, optional .apk-new (absent/present controls), init, binary, package list, world bytes and constraint set, stable process, effective config. Boot recovery runs from guest disk not mounted payload. No physical deployment, no production trust, no confirmed-commit race/concurrency tests, no crash consistency guarantee, no RF/network validation. The serial runner still observes results, not a real SSH disconnection. Lab-only fixture does not constitute production installer.

## Follow-up controls
After rerunning original two rollbacks, a missing completion marker with no upgrade must refuse mutation and leave pending. An explicit test-only reset follows. A separate healthy upgrade is confirmed well before timeout (minimum 15s margin); the candidate must persist past timeout and after reboot, with unchanged package/world/config/effective profile and no rollback record. This is a bounded positive control, NOT a concurrent confirm/timeout protocol. No physical use, no interrupted APK or crash consistency claim.


## Exclusive marker claim
Shared same-filesystem rename primitive now claims pending before any rollback mutation; confirmation uses the same primitive. Two deterministic order controls and 32 concurrent marker-only cases on guest rootfs verify a single winner, no repeat claim and unchanged transaction identity. Entire real APK recovery and early-confirmation sequence is rerun. Not proof of strict deadline linearization, concurrent external package manager exclusion, power-loss durability, recovery resumption or actual simultaneous live APK/confirmation. A recovering marker after interruption is explicitly unsupported and blocks new arming. No physical use.


## CI #3 harness correction and rollback input controls
CI #3 stopped after the two deterministic cases because this BusyBox sleep rejects fractional arguments. Replace fractional polling with bounded integer sleeps and explicit two-worker readiness barrier. Additionally, on a completed healthy r24 transaction, remove the local rollback copy, require explicit failure without mutation, then inject a truncated local copy and require digest failure with the same candidate PID/config/world/sidecar/package state. Explicit test-only operator repair restores the exact pinned original and restarts the worker; timeout rollback must then pass. This is NOT autonomous repair of missing/corrupt recovery files. No interruption inside APK, physical use, or power-loss claims.


## Bounded recovery resume lab
A persistent checkpoint is written after exclusive claim, before APK/config mutation (apk_inflight), and after successful APK return (apk_done). On a different boot, resume only from claimed or apk_done. In-flight, missing checkpoint and same-boot resumption refuse; no repair of partial APK writes. Two fixture pauses followed by normal guest reboot test both safe boundaries; apk_done resumes validation and sidecar/world restoration without replaying APK. Worker log appended across reboot. Assert exactly one downgrade and final baseline bytes/service. No forced power-loss, arbitrary crash durability, external lock, or real hardware claim; result/marker finalization gap remains. Lab only.


## CI #5 false negative and uncertain-state control
CI #5 resume_claimed reached watchdog PASS with r1 post-upgrade hook executed once. Old assertion counted the simulation and actual downgrade messages as two. New assertion requires exactly one simulation begin/end, actual APK begin/end and actual r1 post-upgrade hook, plus existing state/health checks. Adds a synthetic apk_inflight marker while paused BEFORE any mutation, reboot and verify fail-closed, candidate/package/config/world/sidecar preserved. A fixture-only repair restores claimed because absence of mutation is known in this lab; no inference about real interrupted APK. No production use, no forced power loss or arbitrary crash consistency claim.


## CI #6 syntax regression correction
CI #6 stopped at `sh -n guest.sh` (unterminated quote). A generated JavaScript replacement interpreted the regex end anchor followed by single quote as a replacement suffix token and duplicated the old tail. Correct by literal slicing; one final dispatcher and intact anchored regex. Local BusyBox syntax and excerpt replay against CI #5 real hook evidence verified the corrected assertion; duplicated hook negative control rejected. Full guest script syntax and operational tests remain CI gates. No new operational acceptance from CI #6.
