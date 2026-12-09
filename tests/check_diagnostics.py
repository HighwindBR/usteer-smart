"""Validate actual serialized diagnostic snapshots from the policy fixture."""
import json
import sys
with open(sys.argv[1]) as f:
    snapshots = [json.loads(line) for line in f if line.startswith("{")]
assert len(snapshots) == 2
before, after = snapshots
assert before["version"] == "0.2.0-r24" and before["schema_version"] == 1
assert before["response_correlation"] == "uncorrelated"
c = before["counters"]
assert c["band_requests"] == 5 and c["rpc_ok"] == 4 and c["rpc_failed"] == 1
assert c["no_candidate"] == 2
assert len(before["history"]) == 7 and before["history_overwritten"] == 0
assert before["clients"][0]["eligibility"] == "eligible"
assert before["clients"][0]["last_band_decision"] == "rpc_failed"
assert after["history_capacity"] == 128 and len(after["history"]) == 128
assert after["history_overwritten"] == 27
assert [e["seq"] for e in after["history"]] == list(range(28, 156))
assert after["counters"]["responses_accepted"] == 74
assert after["counters"]["responses_rejected"] == 74
assert after["counters"]["band_requests"] == c["band_requests"]
assert after["clients"] == before["clients"]
print("PASS: diagnostic counters, read-only snapshot, ring capacity and chronological overwrite")
