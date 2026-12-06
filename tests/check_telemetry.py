import json
import sys
with open(sys.argv[1]) as f:
    values = [json.loads(line) for line in f if line.startswith("{")]
assert len(values) == 13
d = values[0]
assert d["schema_version"] == 1 and d["mode"] == "observation_only"
assert d["uplink_collection_ttl_ms"] == 3000
assert len(d["uplink"]) == 3
u = {s["collection_source"]: s for s in d["uplink"]}
assert u["nl80211_signal_avg"]["collected_signal_dbm"] == -53
assert u["nl80211_signal_avg"]["collection_age_ms"] == 1 and u["nl80211_signal_avg"]["collection_fresh"]
assert u["ap_event_signal"]["collected_signal_dbm"] == -75
assert u["ap_event_signal"]["collection_age_ms"] == 3000 and not u["ap_event_signal"]["collection_fresh"]
assert u["unknown"]["signal_dbm"] == -68 and not u["unknown"]["collection_present"]
assert "collected_ms" not in u["unknown"] and not u["unknown"]["collection_fresh"]
assert all(s["sample_age"] == "unknown" and not s["steering_eligible"] for s in u.values())
assert len(d["downlink"]) == 2
samples = {s["source"]: s for s in d["downlink"]}
b, l = samples["beacon_report"], samples["link_report"]
assert b["rcpi_raw"] == 138 and b["rsni_raw"] == 0
assert b["standard_rcpi_dbm_x2"] == -82 and b["legacy_alternative_dbm"] == -117
assert b["rsni_status"] == "zero_ambiguous" and b["interpretation"] == "ambiguous"
assert b["receive_age_ms"] == 120000 and not b["fresh"]
assert b["last_receive_age_ms"] == 1 and b["possible_repeat_count"] == 1
assert l["rcpi_raw"] == 148 and l["rsni_raw"] == 60
assert l["standard_rcpi_dbm_x2"] == -72 and l["standard_rsni_db_x2"] == 40
assert l["receive_age_ms"] == 1 and l["fresh"]
assert b["receiver_bssid"] != b["target_bssid"]
assert l["receiver_bssid"] == l["target_bssid"]
assert all(not s["steering_eligible"] for s in samples.values())
print("PASS: telemetry JSON preserves raw values, distinct sources, age, ambiguity and non-eligibility")

assert b["correlation"] == l["correlation"] == "unverified"
assert b["request_mode"] == "unknown" and "request_mode" not in l
assert b["possible_repeat"] and not l["possible_repeat"]
assert b["report_metadata"]["start-time"] == 1234567890123
assert b["report_metadata"]["channel"] == 149
assert b["report_metadata"]["parent-tsf"] == 65535
assert b["report_late"] and not b["report_incapable"] and not b["report_refused"]
assert l["report_metadata"] == {"dialog-token": 1, "rx-antenna-id": 2, "tx-antenna-id": 3}
print("PASS: native report metadata, unverified correlation, repeat hint and report flags")

assert b["correlation_status"] == l["correlation_status"] == "compatible"
assert not b["correlation_verified"] and not l["correlation_verified"]
assert b["compatible_request_id"] == 1 and l["compatible_request_id"] == 2
assert b["compatible_requested_mode"] == 1 and b["request_mode"] == "unknown"
assert b["compatible_request_sent_ms"] == 880000
assert l["compatible_request_sent_ms"] == 999990
h = d["request_history"]
assert h["capacity"] == 128 and h["overwritten"] == 0
assert h["link_window_ms"] == 5000 and h["beacon_window_ms"] == 15000
assert [r["id"] for r in h["requests"]] == [1, 2]
assert h["requests"][0]["requested_op_class"] == 124
assert h["requests"][0]["requested_bssid_scope"] == "wildcard"
assert all(r["rpc_complete"] and r["rpc_status"] == 0 for r in h["requests"])
print("PASS: correlation evidence snapshot and bounded request history JSON")

assert b["quality"]["status"] == "limited"
assert set(b["quality"]["limitations"]) == {
    "receive_age_expired", "rsni_zero_ambiguous", "nonzero_report_mode", "possible_repeat"
}
assert l["quality"]["status"] == "reference_candidate"
assert l["quality"]["limitations"] == []
assert b["calibration_evidence"]["status"] == "not_comparable"
for s in (b, l):
    assert s["quality"]["calibration"] == "uncalibrated"
    assert s["quality"]["rf_sample_age"] == "unknown"
pair = {s["source"]: s for s in values[1]["downlink"]}
e = pair["beacon_report"]["calibration_evidence"]
assert pair["beacon_report"]["quality"]["limitations"] == ["rsni_zero_ambiguous"]
assert e["status"] == "same_link_consistency_only" and not e["calibrated"]
assert e["receive_gap_ms"] == 2
assert e["standard_minus_link_db_x2"] == -10
assert e["alternative_minus_link_db_x2"] == -162
after = {s["source"]: s for s in values[2]["downlink"]}
assert after["beacon_report"]["calibration_evidence"]["status"] == "not_comparable"
assert all(s["quality"]["association_invalidated"] for s in after.values())
assert all("association_not_established_or_invalidated" in s["quality"]["limitations"] for s in after.values())
assert all(not s["steering_eligible"] for v in values for s in v["downlink"])
print("PASS: independent quality limitations, same-link evidence, and disconnect invalidation")

assert b["report_primary_freq_mhz"] == 5745 and b["report_frequency_status"] == "matches_ap_at_receive"
assert l["report_frequency_status"] == "not_reported" and "report_primary_freq_mhz" not in l
changed = {s["source"]: s for s in values[3]["downlink"]}
for sample in changed.values():
    assert sample["target_freq_at_receive_mhz"] == sample["target_freq_current_mhz"] == 5745
    assert sample["target_context_at_receive"] != sample["target_context_current"]
    assert "target_context_changed_or_unknown" in sample["quality"]["limitations"]
    assert "receiver_ap_context_changed_or_unknown" in sample["quality"]["limitations"]
    assert not sample["quality"]["association_context_matches"]
assert values[3]["request_history"]["requests"][2]["ap_context_invalidated"]
mismatch = next(s for s in values[4]["downlink"] if s["source"] == "beacon_report")
assert mismatch["report_primary_freq_mhz"] == 5180
assert mismatch["target_freq_at_receive_mhz"] == 5745
assert mismatch["report_frequency_status"] == "mismatch_at_receive"
assert "report_primary_frequency_unresolved_or_mismatched" in mismatch["quality"]["limitations"]
print("PASS: AP generation invalidation across channel return and independent reported frequency")

late = next(s for s in values[5]['downlink'] if s['source'] == 'beacon_report')
assert late['correlation_status'] == 'rpc_unconfirmed' and not late['correlation_verified']
assert late['pending_request_id_at_receive'] == 4
assert late['pending_request_outcome_current'] == 'rpc_succeeded_unverified'
assert late['possible_repeat_count'] == 1 and late['receive_age_ms'] == 2 and late['last_receive_age_ms'] == 1
assert not late['steering_eligible'] and 'compatible_request_id' not in late
r = values[5]['request_history']['requests'][3]
assert r['pending_reports'] == 1 and r['compatible_reports'] == 0
assert r['observation_status'] == 'pending_report_observed_unverified'
print('PASS: repeat age and pending RPC outcome remain separate from correlation at reception')

def assert_page(d, key, offset, count, more):
    p = d['pagination'][key]
    assert p['offset'] == offset and p['returned'] == count and p['has_more'] == more
    assert (p.get('next_offset') == offset + count) if more else ('next_offset' not in p)

first, second, filtered, absent, full, end = values[6:12]
assert first['pagination']['limit_per_array'] == 1
assert first['pagination']['consistency'] == 'live_best_effort'
for k in ('uplink', 'downlink', 'requests'):
    assert_page(first, k, 0, 1, True)
assert_page(second, 'uplink', 1, 1, True)
assert_page(second, 'downlink', 1, 1, False)
assert_page(second, 'requests', 3, 1, False)
assert first['uplink'][0] != second['uplink'][0]
assert first['downlink'][0]['source'] != second['downlink'][0]['source']
assert second['request_history']['requests'][0]['id'] == 4
assert len(filtered['uplink']) == 1 and filtered['downlink'] == []
assert [r['id'] for r in filtered['request_history']['requests']] == [1]
for k in ('uplink', 'downlink', 'requests'):
    assert_page(absent, k, 0, 0, False)
assert absent['uplink'] == absent['downlink'] == absent['request_history']['requests'] == []
assert full['request_history']['capacity'] == 128
assert len(full['request_history']['requests']) == 16
assert_page(full, 'requests', 0, 16, True)
assert_page(end, 'requests', 96, 32, False)
assert end['request_history']['requests'][-1]['id'] == 132
assert_page(end, 'uplink', 100, 0, False)
assert_page(end, 'downlink', 100, 0, False)
print('PASS: independent bounded pages, matching filters, ring limits and empty tails')

replay = next(s for s in values[12]['downlink'] if s['source'] == 'beacon_report')
assert replay['rcpi_raw'] == 139 and replay['receive_age_ms'] == 2
assert replay['previous_beacon_capacity'] == 2
assert replay['displaced_possible_repeat_count'] == 1
assert replay['last_displaced_possible_repeat_ms'] == 1030202
assert replay['target_context_at_receive'] != replay['target_context_current']
assert not replay['steering_eligible']
print('PASS: displaced beacon repeat retains newer evidence and observed context')
