"""Source-level merge regression guards for the experimental W6x sync branch.

These are IN ADDITION to compiled native tests, not a substitute for them.
"""
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[1]


def source(name):
    return (ROOT / name).read_text(encoding="utf-8")


class UpstreamContracts(unittest.TestCase):
    def test_probe_steering_config_mapping(self):
        self.assertIn("_cfg(BOOL, probe_steering)", source("ubus.c"))
        self.assertIn("uci_option_to_json_bool \"$cfg\" probe_steering",
                      source("openwrt/usteer-ng/files/etc/init.d/usteer"))

    def test_btm_suppression_config_mapping(self):
        self.assertIn("_cfg(BOOL, suppress_btm_query_replies)", source("ubus.c"))
        self.assertIn('uci_option_to_json_bool "$cfg" suppress_btm_query_replies',
                      source("openwrt/usteer-ng/files/etc/init.d/usteer"))

    def test_all_config_api_fields_have_init_mapping(self):
        import re
        b = source("ubus.c")
        init = source("openwrt/usteer-ng/files/etc/init.d/usteer")
        keys = set(re.findall(r"_cfg\((?:BOOL|U32|I32|ARRAY_CB|STRING_CB),\s*(\w+)\)", b))
        self.assertIn("target_measurement_enabled", keys)
        self.assertIn("roam_beacon_req_interval", keys)
        self.assertIn("reassociation_delay", keys)
        mapping = init.split("uci_usteer() {", 1)[1].split("load_config() {", 1)[0]
        for key in sorted(keys - {"interfaces"}):
            self.assertRegex(mapping, r"\b" + re.escape(key) + r"\b", key)
        self.assertIn("json_add_array interfaces", init)

    def test_refresh_ssid_and_invalidate_telemetry(self):
        x = source("local_node.c")
        self.assertEqual(x.count("static void\nusteer_check_node_enabled("), 1)
        self.assertEqual(x.count("static void\nusteer_node_run_update_script("), 1)
        self.assertIn('[MSG_SSID] = { "ssid", BLOBMSG_TYPE_STRING }', x)
        self.assertIn("usteer_telemetry_context_changed(node);\n"
                      "\t\t\tsnprintf(node->ssid", x)
        self.assertIn("usteer_local_node_pending_bss_tm_free(ln)", x)
        self.assertIn("usteer_local_node_handle_beacon_report(struct usteer_local_node *ln,", x)
        self.assertIn("usteer_local_node_handle_beacon_report(ln, msg)", x)

    def test_paced_rrm_beacon_and_safe_rpc_correlation(self):
        p = source("policy.c")
        b = source("ubus.c")
        h = source("usteer.h")
        self.assertIn("usteer_policy_trigger_client_scan(si);", p)
        self.assertIn("usteer_assoc_unchanged(si, epoch)", p)
        self.assertIn("roam_beacon_req_interval", p)
        self.assertIn("BEACON_MEASUREMENT_TABLE", p)
        self.assertIn("usteer_ubus_beacon_request(", b)
        self.assertEqual(b.count("usteer_ubus_beacon_request("), 1)
        self.assertIn("request_id = usteer_request_begin(MEAS_SOURCE_BEACON", b)
        self.assertIn("usteer_request_finish(request_id, ret)", b)
        self.assertNotIn("int usteer_ubus_trigger_client_scan(", b)
        self.assertIn("usteer_ubus_beacon_request(&station, &scan)", source("tests/request_rpc.c"))
        self.assertIn("_cfg(U32, roam_beacon_req_interval)", b)
        self.assertIn("uint32_t roam_beacon_req_interval;", h)

    def test_band_reason_preserves_missing_signal_guards(self):
        p = source("policy.c")
        self.assertIn("UEV_SELECT_REASON_BAND", p)
        self.assertIn("signal_cur == NO_SIGNAL || signal_new == NO_SIGNAL", p)
        self.assertIn("(int64_t)signal_new - signal_cur", p)
        self.assertIn("candidate_reasons", p)
        self.assertIn("UEV_SELECT_REASON_BAND", source("event.h"))

    def test_node_channel_and_operating_class_api(self):
        b = source("ubus.c")
        self.assertIn('blobmsg_add_u32(buf, "channel", node->channel)', b)
        self.assertIn('blobmsg_add_u32(buf, "op_class", node->op_class)', b)

    def test_6ghz_state_persists_on_sta_and_remote(self):
        self.assertIn("seen_6ghz", source("usteer.h"))
        self.assertIn("seen_6ghz", source("remote.c"))
        self.assertIn("seen_6ghz", source("sta.c"))

    def test_staging_only_unchanged_release_version(self):
        m = source("ci/w6x-reliability/Makefile")
        self.assertIn("PKG_VERSION:=0.2.0", m)
        self.assertIn("PKG_RELEASE:=24", m)
        self.assertIn("laboratory only", m)


if __name__ == "__main__":
    unittest.main()
