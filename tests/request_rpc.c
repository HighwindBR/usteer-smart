/* SPDX-License-Identifier: GPL-2.0-only */
#include "../usteer.h"
#include "../node.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <libubox/avl-cmp.h>

struct usteer_config config;
struct ubus_context *ubus_ctx;
struct avl_tree local_nodes;
uint64_t current_time = 1000000;
static int calls, rpc_status;
static bool supported = true;
static unsigned int modes = 2;
static struct sta station;
static struct usteer_local_node ln;
void debug_msg(int level, const char *func, int line, const char *format, ...)
{
	(void)level; (void)func; (void)line; (void)format;
}
bool usteer_sta_supports_link_measurement(struct sta_info *si)
{
	(void)si;
	return supported;
}
bool usteer_sta_supports_beacon_measurement_mode(struct sta_info *si, enum usteer_beacon_measurement_mode mode)
{
	(void)si;
	return supported && (modes & (1U << mode));
}
int ubus_invoke_fd(struct ubus_context *ctx, uint32_t obj, const char *method,
	struct blob_attr *msg, ubus_data_handler_t cb, void *priv, int timeout, int fd)
{
	const struct usteer_measurement_request *r;
	enum { ADDR, MODE, CLASS, CH, DUR, POWER, MAX_POWER, SSID, BSSID, MAX };
	static const struct blobmsg_policy p[MAX] = {
		[ADDR] = { "addr", BLOBMSG_TYPE_STRING },
		[MODE] = { "mode", BLOBMSG_TYPE_INT32 },
		[CLASS] = { "op_class", BLOBMSG_TYPE_INT32 },
		[CH] = { "channel", BLOBMSG_TYPE_INT32 },
		[DUR] = { "duration", BLOBMSG_TYPE_INT32 },
		[POWER] = { "tx-power-used", BLOBMSG_TYPE_INT32 },
		[MAX_POWER] = { "tx-power-max", BLOBMSG_TYPE_INT32 },
		[SSID] = { "ssid", BLOBMSG_TYPE_STRING },
		[BSSID] = { "bssid", BLOBMSG_TYPE_STRING },
	};
	struct blob_attr *tb[MAX];
	(void)ctx; (void)cb; (void)priv; (void)fd;
	assert(obj == ln.obj_id);
	assert(timeout == 100 && !blobmsg_parse(p, MAX, tb, blob_data(msg), blob_len(msg)));
	calls++;
	assert(usteer_request_count() == (uint32_t)calls);
	r = usteer_request_at(calls - 1);
	assert(r && !r->rpc_complete && r->sent_ms == current_time);
	assert(!memcmp(r->mac, station.addr, 6) && !memcmp(r->receiver, ln.node.bssid, 6));
	assert(tb[ADDR] && !strcmp(blobmsg_get_string(tb[ADDR]), "01:00:00:00:00:00"));
	if (!strcmp(method, "link_measurement_req")) {
		struct usteer_report_metadata m = {
			.present = 1U << REPORT_DIALOG_TOKEN, .value = { [REPORT_DIALOG_TOKEN] = 1 }
		};
		assert(r->source == MEAS_SOURCE_LINK && tb[POWER] && tb[MAX_POWER]);
		assert(blobmsg_get_u32(tb[POWER]) == 5 && blobmsg_get_u32(tb[MAX_POWER]) == 10);
		assert(usteer_request_correlate(MEAS_SOURCE_LINK, station.addr, ln.node.bssid,
			ln.node.bssid, "", &m, current_time).status == CORRELATION_RPC_UNCONFIRMED);
	} else {
		assert(!strcmp(method, "rrm_beacon_req"));
		assert(r->source == MEAS_SOURCE_BEACON && tb[MODE] && tb[CLASS] && tb[CH] && tb[DUR] && tb[SSID]);
		assert(r->mode == blobmsg_get_u32(tb[MODE]));
		assert(r->op_class == blobmsg_get_u32(tb[CLASS]));
		assert(r->channel == blobmsg_get_u32(tb[CH]));
		assert(r->duration == blobmsg_get_u32(tb[DUR]));
		assert(!strcmp(r->ssid, blobmsg_get_string(tb[SSID])));
		if (r->directed) {
			assert(tb[BSSID] && !strcmp(blobmsg_get_string(tb[BSSID]), "04:00:00:00:00:00"));
			assert(r->target_bssid[0] == 4);
		} else {
			assert(!tb[BSSID]);
		}
	}
	return rpc_status;
}
int main(void)
{
	struct sta_info si = {};
	struct usteer_node target = {};
	struct usteer_beacon_request scan = {
		.mode = BEACON_MEASUREMENT_ACTIVE,
		.op_class = 1, .channel = 0,
	};
	uint64_t id;
	struct usteer_report_metadata bm = { .present = (1U << REPORT_OP_CLASS) | (1U << REPORT_CHANNEL),
		.value = { [REPORT_OP_CLASS] = 124, [REPORT_CHANNEL] = 149 } };
	station.addr[0] = 1;
	ln.node.bssid[0] = 2;
	ln.obj_id = 123;
	avl_init(&local_nodes, avl_strcmp, false, NULL);
	ln.node.avl.key = "hostapd.lab24";
	assert(!avl_insert(&local_nodes, &ln.node.avl));
	scan.obj_id = ln.obj_id;
	strcpy(scan.ssid, "lab");
	strcpy(ln.node.ssid, "lab");
	si.sta = &station; si.node = &ln.node;
	si.connected = STA_CONNECTED;
	config.roam_scan_interval = 10000;
	supported = false;
	assert(!usteer_ubus_trigger_link_measurement(&si));
	/* The policy scheduler checks capability before creating a Beacon request. */
	assert(!usteer_sta_supports_beacon_measurement_mode(&si, BEACON_MEASUREMENT_ACTIVE));
	assert(!calls && !usteer_request_count());
	supported = true;
	assert(!usteer_ubus_trigger_link_measurement(&si));
	assert(usteer_request_at(0)->rpc_complete && usteer_request_at(0)->rpc_status == 0);
	rpc_status = 7;
	assert(usteer_ubus_beacon_request(&station, &scan) == 7);
	assert(usteer_request_at(1)->rpc_complete && usteer_request_at(1)->rpc_status == 7);
	assert(usteer_request_at(1)->op_class == 1 && usteer_request_at(1)->duration == 100);
	rpc_status = 0;
	scan.op_class = 12;
	assert(!usteer_ubus_beacon_request(&station, &scan));
	assert(usteer_request_at(2)->op_class == 12 && usteer_request_at(2)->rpc_status == 0);
	assert(calls == 3);
	ln.node.freq = 2462; ln.node.channel = 11;
	target.bssid[0] = 4; target.freq = 5745; target.channel = 149;
	strcpy(target.ssid, "lab");
	config.local_mode = true;
	assert(usteer_ubus_target_measurement(&si, &target, &id) == UBUS_STATUS_PERMISSION_DENIED);
	assert(!id && calls == 3);
	config.target_measurement_enabled = true;
	assert(usteer_ubus_target_measurement(&si, &target, &id) == UBUS_STATUS_PERMISSION_DENIED); /* recent wildcard */
	current_time += USTEER_BEACON_WINDOW_MS;
	target.freq = 5500; target.channel = 100;
	assert(usteer_ubus_target_measurement(&si, &target, &id) == UBUS_STATUS_NOT_SUPPORTED);
	target.freq = 5745; target.channel = 149;
	config.roam_scan_snr = -65;
	assert(usteer_ubus_target_measurement(&si, &target, &id) == UBUS_STATUS_PERMISSION_DENIED);
	config.roam_scan_snr = 0;
	assert(!usteer_ubus_target_measurement(&si, &target, &id) && id == 4 && calls == 4);
	assert(usteer_request_at(3)->directed && usteer_request_at(3)->mode == 1 &&
		usteer_request_at(3)->duration == 30 && usteer_request_at(3)->op_class == 124);
	assert(usteer_request_correlate(MEAS_SOURCE_BEACON, station.addr, ln.node.bssid,
		target.bssid, "lab", &bm, current_time).status == CORRELATION_COMPATIBLE);
	assert(usteer_request_correlate(MEAS_SOURCE_BEACON, station.addr, ln.node.bssid,
		ln.node.bssid, "lab", &bm, current_time).status == CORRELATION_SCOPE_MISMATCH);
	usteer_request_observe(id, false);
	usteer_request_observe(id, true);
	assert(usteer_request_at(3)->compatible_reports == 2 && usteer_request_at(3)->flagged_reports == 1);
	current_time += USTEER_TARGET_INTERVAL_MS - 1;
	assert(usteer_ubus_target_measurement(&si, &target, &id) == UBUS_STATUS_PERMISSION_DENIED);
	current_time++;
	modes = 1;
	rpc_status = 7;
	assert(usteer_ubus_target_measurement(&si, &target, &id) == 7 && id == 5 && calls == 5);
	assert(usteer_request_at(4)->mode == 0 && usteer_request_at(4)->duration == 110);
	assert(usteer_ubus_target_measurement(&si, &target, &id) == UBUS_STATUS_PERMISSION_DENIED);
	current_time += USTEER_TARGET_INTERVAL_MS;
	modes = 4; rpc_status = 0;
	assert(!usteer_ubus_target_measurement(&si, &target, &id) && id == 6 && calls == 6);
	assert(usteer_request_at(5)->mode == 2 && usteer_request_at(5)->duration == 0);
	puts("PASS: targeted BSSID, primary channel, mode fallback, default off, overlap guard, global cooldown including failed RPC");
	puts("PASS: actual measurement RPC construction, unchanged call count/payload, pending observation and result tracking");
	return 0;
}
