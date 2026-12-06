import json
import sys
with open(sys.argv[1]) as f:
    values = [json.loads(line) for line in f if line.startswith("{")]
assert len(values) == 1
d = values[0]
assert d["schema_version"] == 1 and d["mode"] == "observation_only"
assert d["uplink"] == []
assert len(d["downlink"]) == 2
samples = {s["source"]: s for s in d["downlink"]}
b, l = samples["beacon_report"], samples["link_report"]
assert b["rcpi_raw"] == 138 and b["rsni_raw"] == 0
assert b["standard_rcpi_dbm_x2"] == -82 and b["legacy_alternative_dbm"] == -117
assert b["rsni_status"] == "zero_ambiguous" and b["interpretation"] == "ambiguous"
assert b["receive_age_ms"] == 120000 and not b["fresh"]
assert l["rcpi_raw"] == 148 and l["rsni_raw"] == 60
assert l["standard_rcpi_dbm_x2"] == -72 and l["standard_rsni_db_x2"] == 40
assert l["receive_age_ms"] == 1 and l["fresh"]
assert b["receiver_bssid"] != b["target_bssid"]
assert l["receiver_bssid"] == l["target_bssid"]
assert all(not s["steering_eligible"] for s in samples.values())
print("PASS: telemetry JSON preserves raw values, distinct sources, age, ambiguity and non-eligibility")
