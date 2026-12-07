# Post-sync Beacon lifecycle regression — laboratory only

Base: `0a590d3915e52898300cd859a06f0a6140237be6`. CI #47 passed native integration and ARM SDK build, including same-name upgrade/downgrade in a disposable APK root. Deployment remains blocked.

Static review: paced Beacon requests are held per STA; disconnect invalidates request correlation and telemetry, but queue cleanup is called on full STA deletion. A queued entry stores a source object ID, not an association epoch. The new test seeds one pending request on a single local association and invokes the actual disconnect function. Expected desired contract: old queued request and timestamp are cleared. A failure establishes the queue-state mismatch in this narrow fixture, not a reproduced radio failure. This commit intentionally adds only the regression test (red-first); no production behavior changes.

Follow-up: test actual scheduler pacing, source-specific cancellation with multiple BSSs, same-BSS reassociation, SSID/context change, AP removal, active/table fallback, and candidate selection. Validate that stale requests never get associated with a new connection. Keep Smart Telemetry branch unchanged until fixes and tests pass. No physical router action authorized.
