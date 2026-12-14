/*
 *   This program is free software; you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation; either version 2 of the License.
 *
 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.
 *
 *   You should have received a copy of the GNU General Public License
 *   along with this program; if not, write to the Free Software
 *   Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA 02111-1307, USA.
 *
 *   Copyright (C) 2020 embedd.ch 
 *   Copyright (C) 2020 Felix Fietkau <nbd@nbd.name> 
 *   Copyright (C) 2020 John Crispin <john@phrozen.org> 
 */

#include <sys/types.h>
#include <sys/socket.h>
#include <net/ethernet.h>
#include <stdlib.h>
#ifdef linux
#include <netinet/ether.h>
#endif

#include "usteer.h"
#include "config_safety.h"
#include "node.h"
#include "event.h"
#ifdef USTEER_OBSERVER_LAB
#include "observer/daemon_lifetime.h"
#endif

static struct blob_buf b;
static KVLIST(host_info, kvlist_blob_len);

static void *
blobmsg_open_table_mac(struct blob_buf *buf, uint8_t *addr)
{
	char str[20];
	sprintf(str, MAC_ADDR_FMT, MAC_ADDR_DATA(addr));
	return blobmsg_open_table(buf, str);
}

static int
usteer_ubus_get_clients(struct ubus_context *ctx, struct ubus_object *obj,
		       struct ubus_request_data *req, const char *method,
		       struct blob_attr *msg)
{
	struct sta_info *si;
	struct sta *sta;
	void *_s, *_cur_n;

	blob_buf_init(&b, 0);
	avl_for_each_element(&stations, sta, avl) {
		_s = blobmsg_open_table_mac(&b, sta->addr);
		list_for_each_entry(si, &sta->nodes, list) {
			_cur_n = blobmsg_open_table(&b, usteer_node_name(si->node));
			blobmsg_add_u8(&b, "connected", si->connected);
			blobmsg_add_u32(&b, "signal", si->signal);
			blobmsg_close_table(&b, _cur_n);
		}
		blobmsg_close_table(&b, _s);
	}
	ubus_send_reply(ctx, req, b.head);
	return 0;
}

static struct blobmsg_policy client_arg[] = {
	{ .name = "address", .type = BLOBMSG_TYPE_STRING, },
};

static void
usteer_ubus_add_stats(struct sta_info_stats *stats, const char *name)
{
	void *s;

	s = blobmsg_open_table(&b, name);
	blobmsg_add_u32(&b, "requests", stats->requests);
	blobmsg_add_u32(&b, "blocked_cur", stats->blocked_cur);
	blobmsg_add_u32(&b, "blocked_total", stats->blocked_total);
	blobmsg_close_table(&b, s);
}

static int
usteer_ubus_get_client_info(struct ubus_context *ctx, struct ubus_object *obj,
			   struct ubus_request_data *req, const char *method,
			   struct blob_attr *msg)
{
	struct sta_info *si;
	struct sta *sta;
	struct blob_attr *mac_str;
	uint8_t *mac;
	void *_n, *_cur_n, *_s;
	int i;

	blobmsg_parse(client_arg, 1, &mac_str, blob_data(msg), blob_len(msg));
	if (!mac_str)
		return UBUS_STATUS_INVALID_ARGUMENT;

	mac = (uint8_t *) ether_aton(blobmsg_data(mac_str));
	if (!mac)
		return UBUS_STATUS_INVALID_ARGUMENT;

	sta = usteer_sta_get(mac, false);
	if (!sta)
		return UBUS_STATUS_NOT_FOUND;

	blob_buf_init(&b, 0);
	blobmsg_add_u8(&b, "2ghz", sta->seen_2ghz);
	blobmsg_add_u8(&b, "5ghz", sta->seen_5ghz);
	blobmsg_add_u8(&b, "6ghz", sta->seen_6ghz);
	_n = blobmsg_open_table(&b, "nodes");
	list_for_each_entry(si, &sta->nodes, list) {
		_cur_n = blobmsg_open_table(&b, usteer_node_name(si->node));
		blobmsg_add_u8(&b, "connected", si->connected);
		blobmsg_add_u32(&b, "signal", si->signal);
		_s = blobmsg_open_table(&b, "stats");
		for (i = 0; i < __EVENT_TYPE_MAX; i++)
			usteer_ubus_add_stats(&si->stats[i], event_types[i]);
		blobmsg_close_table(&b, _s);
		blobmsg_close_table(&b, _cur_n);
	}
	blobmsg_close_table(&b, _n);

	ubus_send_reply(ctx, req, b.head);

	return 0;
}

enum cfg_type {
	CFG_BOOL,
	CFG_I32,
	CFG_U32,
	CFG_ARRAY_CB,
	CFG_STRING_CB,
};

struct cfg_item {
	enum cfg_type type;
	union {
		bool *BOOL;
		uint32_t *U32;
		int32_t *I32;
		struct {
			void (*set)(struct blob_attr *data);
			void (*get)(struct blob_buf *buf);
		} CB;
	} ptr;
};

#define __config_items \
	_cfg(BOOL, syslog), \
	_cfg(U32, debug_level), \
	_cfg(BOOL, ipv6), \
	_cfg(BOOL, local_mode), \
	_cfg(U32, sta_block_timeout), \
	_cfg(U32, local_sta_timeout), \
	_cfg(U32, local_sta_update), \
	_cfg(U32, max_neighbor_reports), \
	_cfg(U32, max_retry_band), \
	_cfg(U32, seen_policy_timeout), \
	_cfg(U32, measurement_report_timeout), \
	_cfg(U32, load_balancing_threshold), \
	_cfg(U32, band_steering_threshold), \
	_cfg(U32, remote_update_interval), \
	_cfg(U32, remote_node_timeout), \
	_cfg(BOOL, assoc_steering), \
	_cfg(BOOL, probe_steering), \
	_cfg(BOOL, suppress_btm_query_replies), \
	_cfg(U32, aggressiveness), \
	_cfg(U32, reassociation_delay), \
	_cfg(ARRAY_CB, aggressiveness_mac_list), \
	_cfg(I32, min_connect_snr), \
	_cfg(I32, min_snr), \
	_cfg(U32, min_snr_kick_delay), \
	_cfg(U32, steer_reject_timeout), \
	_cfg(U32, roam_process_timeout), \
	_cfg(I32, roam_scan_snr), \
	_cfg(U32, roam_scan_tries), \
	_cfg(U32, roam_scan_timeout), \
	_cfg(U32, roam_scan_interval), \
	_cfg(I32, roam_trigger_snr), \
	_cfg(U32, roam_trigger_interval), \
	_cfg(U32, roam_kick_delay), \
	_cfg(U32, signal_diff_threshold), \
	_cfg(U32, initial_connect_delay), \
	_cfg(BOOL, load_kick_enabled), \
	_cfg(U32, load_kick_threshold), \
	_cfg(U32, load_kick_delay), \
	_cfg(U32, load_kick_min_clients), \
	_cfg(U32, load_kick_reason_code), \
	_cfg(U32, band_steering_interval), \
	_cfg(I32, band_steering_min_snr), \
	_cfg(U32, band_steering_signal_threshold), \
	_cfg(U32, link_measurement_interval), \
	_cfg(BOOL, target_measurement_enabled), \
	_cfg(U32, roam_beacon_req_interval), \
	_cfg(ARRAY_CB, interfaces), \
	_cfg(STRING_CB, node_up_script), \
	_cfg(ARRAY_CB, event_log_types), \
	_cfg(ARRAY_CB, ssid_list)

enum cfg_items {
#define _cfg(_type, _name) CFG_##_name
	__config_items,
#undef _cfg
	__CFG_MAX,
};

static const struct blobmsg_policy config_policy[__CFG_MAX] = {
#define _cfg_policy(_type, _name) [CFG_##_name] = { .name = #_name, .type = BLOBMSG_TYPE_ ## _type }
#define _cfg_policy_BOOL(_name) _cfg_policy(BOOL, _name)
#define _cfg_policy_U32(_name) _cfg_policy(INT32, _name)
#define _cfg_policy_I32(_name) _cfg_policy(INT32, _name)
#define _cfg_policy_ARRAY_CB(_name) _cfg_policy(ARRAY, _name)
#define _cfg_policy_STRING_CB(_name) _cfg_policy(STRING, _name)
#define _cfg(_type, _name) _cfg_policy_##_type(_name)
	__config_items,
#undef _cfg
};

static const struct cfg_item config_data[__CFG_MAX] = {
#define _cfg_data_BOOL(_name) .ptr.BOOL = &config._name
#define _cfg_data_U32(_name) .ptr.U32 = &config._name
#define _cfg_data_I32(_name) .ptr.I32 = &config._name
#define _cfg_data_ARRAY_CB(_name) .ptr.CB = { .set = config_set_##_name, .get = config_get_##_name }
#define _cfg_data_STRING_CB(_name) .ptr.CB = { .set = config_set_##_name, .get = config_get_##_name }
#define _cfg(_type, _name) [CFG_##_name] = { .type = CFG_##_type, _cfg_data_##_type(_name) }
	__config_items,
#undef _cfg
};

static int
usteer_ubus_get_config(struct ubus_context *ctx, struct ubus_object *obj,
		      struct ubus_request_data *req, const char *method,
		      struct blob_attr *msg)
{
	int i;

	blob_buf_init(&b, 0);
	for (i = 0; i < __CFG_MAX; i++) {
		switch(config_data[i].type) {
		case CFG_BOOL:
			blobmsg_add_u8(&b, config_policy[i].name,
					*config_data[i].ptr.BOOL);
			break;
		case CFG_I32:
		case CFG_U32:
			blobmsg_add_u32(&b, config_policy[i].name,
					*config_data[i].ptr.U32);
			break;
		case CFG_ARRAY_CB:
		case CFG_STRING_CB:
			config_data[i].ptr.CB.get(&b);
			break;
		}
	}
	ubus_send_reply(ctx, req, b.head);
	return 0;
}

int
usteer_config_apply(struct blob_attr *msg, bool full, bool validate_only)
{
	struct blob_attr *tb[__CFG_MAX], *cur;
	unsigned int rem;
	bool was_btm_suppressed = config.suppress_btm_query_replies;
	bool was_roam_enabled = config.roam_scan_snr || config.roam_trigger_snr;
	bool seen[__CFG_MAX] = {};
	struct usteer_interface_stage *iface_stage = NULL;
	struct blob_attr *ssid_stage = NULL, *mac_stage = NULL;
	char *script_stage = NULL;
	bool apply_ssid, apply_mac, apply_script;
	int i;

	/* Validate known fields before changing live state. Unknown keys
	 * remain ignored for compatibility with existing clients. */
	/* libubox rejects zero-length input; an empty request has no fields. */
	memset(tb, 0, sizeof(tb));
	rem = 0;
	if (msg && blob_len(msg) &&
	    blobmsg_parse(config_policy, __CFG_MAX, tb, blob_data(msg), blob_len(msg)))
		return UBUS_STATUS_INVALID_ARGUMENT;
	if (msg) {
	blob_for_each_attr(cur, msg, rem) {
		if (!blobmsg_check_attr_len(cur, true, rem))
			return UBUS_STATUS_INVALID_ARGUMENT;
		for (i = 0; i < __CFG_MAX; i++) {
			if (strcmp(blobmsg_name(cur), config_policy[i].name))
				continue;
			if (seen[i] || !tb[i] ||
			    blobmsg_type(cur) != config_policy[i].type)
				return UBUS_STATUS_INVALID_ARGUMENT;
			seen[i] = true;
			break;
		}
	}
	if (rem)
		return UBUS_STATUS_INVALID_ARGUMENT;
	}
	for (i = 0; i < __CFG_MAX; i++) {
		if (tb[i] && config_data[i].type == CFG_ARRAY_CB &&
		    !blobmsg_check_attr_list_len(tb[i], BLOBMSG_TYPE_STRING, blob_raw_len(tb[i])))
			return UBUS_STATUS_INVALID_ARGUMENT;
	}
	if (tb[CFG_aggressiveness] &&
	    !usteer_config_aggressiveness_valid(blobmsg_get_u32(tb[CFG_aggressiveness])))
		return UBUS_STATUS_INVALID_ARGUMENT;
	if (tb[CFG_local_sta_update] &&
	    !usteer_config_update_interval_valid(blobmsg_get_u32(tb[CFG_local_sta_update])))
		return UBUS_STATUS_INVALID_ARGUMENT;
	/* Beacon zero selects full scan; positive delays cross signed uloop. */
	if (tb[CFG_roam_beacon_req_interval] &&
	    !usteer_config_beacon_interval_valid(blobmsg_get_u32(tb[CFG_roam_beacon_req_interval])))
		return UBUS_STATUS_INVALID_ARGUMENT;
	/* These lifetimes cross an int-millisecond timeout API. Zero is not a disable value. */
	if ((tb[CFG_local_sta_timeout] &&
	     !usteer_config_update_interval_valid(blobmsg_get_u32(tb[CFG_local_sta_timeout]))) ||
	    (tb[CFG_measurement_report_timeout] &&
	     !usteer_config_update_interval_valid(blobmsg_get_u32(tb[CFG_measurement_report_timeout]))) ||
	    (tb[CFG_remote_update_interval] &&
	     !usteer_config_update_interval_valid(blobmsg_get_u32(tb[CFG_remote_update_interval]))))
		return UBUS_STATUS_INVALID_ARGUMENT;
	if (tb[CFG_aggressiveness_mac_list]) {
		blobmsg_for_each_attr(cur, tb[CFG_aggressiveness_mac_list], rem) {
			uint8_t mac[6];
			uint32_t level;
			if (!usteer_parse_aggressiveness(blobmsg_get_string(cur), mac, &level))
				return UBUS_STATUS_INVALID_ARGUMENT;
		}
	}
	if (validate_only)
		return 0;

	/* Stage every allocating setter before mutating any live state.
	 * Rejected transactions must leave policies and transport untouched. */
	apply_ssid = full || tb[CFG_ssid_list];
	apply_mac = full || tb[CFG_aggressiveness_mac_list];
	apply_script = tb[CFG_node_up_script] != NULL;
	if (apply_ssid && tb[CFG_ssid_list] && blobmsg_len(tb[CFG_ssid_list])) {
		ssid_stage = blob_memdup(tb[CFG_ssid_list]);
		if (!ssid_stage)
			goto oom;
	}
	if (apply_mac && tb[CFG_aggressiveness_mac_list] &&
	    blobmsg_len(tb[CFG_aggressiveness_mac_list])) {
		mac_stage = blob_memdup(tb[CFG_aggressiveness_mac_list]);
		if (!mac_stage)
			goto oom;
	}
	if (apply_script && *blobmsg_get_string(tb[CFG_node_up_script])) {
		script_stage = strdup(blobmsg_get_string(tb[CFG_node_up_script]));
		if (!script_stage)
			goto oom;
	}
	if (config_prepare_interfaces(tb[CFG_interfaces], &iface_stage))
		goto oom;

	if (full)
		usteer_init_defaults();
	for (i = 0; i < __CFG_MAX; i++) {
		/* Omitted fields in partial updates are not clearing requests. */
		if (!full && !tb[i])
			continue;
		switch(config_data[i].type) {
		case CFG_BOOL:
			if (!tb[i])
				continue;

			*config_data[i].ptr.BOOL = blobmsg_get_u8(tb[i]);
			break;
		case CFG_I32:
		case CFG_U32:
			if (!tb[i])
				continue;

			*config_data[i].ptr.U32 = blobmsg_get_u32(tb[i]);
			break;
		case CFG_ARRAY_CB:
		case CFG_STRING_CB:
			/* The resource-owning callbacks commit preallocated data below. */
			if (i == CFG_ssid_list || i == CFG_aggressiveness_mac_list ||
			    i == CFG_interfaces || i == CFG_node_up_script)
				break;
			config_data[i].ptr.CB.set(tb[i]);
			break;
		}
	}
	if (apply_ssid) {
		config_commit_ssid_list(ssid_stage);
		ssid_stage = NULL;
	}
	if (apply_mac) {
		config_commit_aggressiveness_mac_list(mac_stage);
		mac_stage = NULL;
	}
	if (apply_script) {
		config_commit_node_up_script(script_stage);
		script_stage = NULL;
	}
	config_commit_interfaces(iface_stage);
	iface_stage = NULL;

	/* Only after the complete config has been accepted and applied.
	 * Invalidation is generation-based, not a reentrant list free.
	 * Even an accepted no-op conservatively invalidates in-flight decisions. */
	usteer_policy_config_generation++;
#ifdef USTEER_OBSERVER_LAB
	obs_daemon_scope_boundary();
#endif
	if (!was_btm_suppressed && config.suppress_btm_query_replies)
		usteer_local_node_invalidate_btm_queries();
	if (was_roam_enabled && !config.roam_scan_snr && !config.roam_trigger_snr)
		usteer_policy_invalidate_beacon_requests();

	usteer_sta_load_each_aggressiveness();
	usteer_interface_init();

	return 0;
oom:
	free(ssid_stage);
	free(mac_stage);
	free(script_stage);
	config_discard_interfaces(iface_stage);
	return UBUS_STATUS_NO_MEMORY;
}

static int
usteer_ubus_set_config(struct ubus_context *ctx, struct ubus_object *obj,
			      struct ubus_request_data *req, const char *method,
			      struct blob_attr *msg)
{
	return usteer_config_apply(msg, !strcmp(method, "set_config"), false);
}

void usteer_dump_node(struct blob_buf *buf, struct usteer_node *node)
{
	void *c, *roam_events;

	c = blobmsg_open_table(buf, usteer_node_name(node));
	blobmsg_printf(buf, "bssid", MAC_ADDR_FMT, MAC_ADDR_DATA(node->bssid));
	blobmsg_add_string(buf, "ssid", node->ssid);
	blobmsg_add_u32(buf, "freq", node->freq);
	blobmsg_add_u32(buf, "channel", node->channel);
	blobmsg_add_u32(buf, "op_class", node->op_class);
	blobmsg_add_u32(buf, "n_assoc", node->n_assoc);
	blobmsg_add_u32(buf, "noise", node->noise);
	blobmsg_add_u32(buf, "load", node->load);
	blobmsg_add_u32(buf, "max_assoc", node->max_assoc);

	roam_events = blobmsg_open_table(buf, "roam_events");
	blobmsg_add_u32(buf, "source", node->roam_events.source);
	blobmsg_add_u32(buf, "target", node->roam_events.target);
	blobmsg_close_table(buf, roam_events);

	if (node->rrm_nr)
		blobmsg_add_field(buf, BLOBMSG_TYPE_ARRAY, "rrm_nr",
				  blobmsg_data(node->rrm_nr),
				  blobmsg_data_len(node->rrm_nr));
	if (node->node_info)
		blobmsg_add_field(buf, BLOBMSG_TYPE_TABLE, "node_info",
				  blob_data(node->node_info),
				  blob_len(node->node_info));

	blobmsg_close_table(buf, c);
}

void usteer_dump_host(struct blob_buf *buf, struct usteer_remote_host *host)
{
	void *c;

	c = blobmsg_open_table(buf, host->addr);
	blobmsg_add_u32(buf, "id", (uint32_t)(uintptr_t)host->avl.key);
	if (host->host_info)
		blobmsg_add_field(buf, BLOBMSG_TYPE_TABLE, "host_info",
				  blobmsg_data(host->host_info),
				  blobmsg_len(host->host_info));
	blobmsg_close_table(buf, c);
}

static int
usteer_ubus_local_info(struct ubus_context *ctx, struct ubus_object *obj,
		      struct ubus_request_data *req, const char *method,
		      struct blob_attr *msg)
{
	struct usteer_node *node;

	blob_buf_init(&b, 0);

	for_each_local_node(node)
		usteer_dump_node(&b, node);

	ubus_send_reply(ctx, req, b.head);

	return 0;
}

static int
usteer_ubus_remote_hosts(struct ubus_context *ctx, struct ubus_object *obj,
			 struct ubus_request_data *req, const char *method,
			 struct blob_attr *msg)
{
	struct usteer_remote_host *host;

	blob_buf_init(&b, 0);

	avl_for_each_element(&remote_hosts, host, avl)
		usteer_dump_host(&b, host);

	ubus_send_reply(ctx, req, b.head);

	return 0;
}

static int
usteer_ubus_remote_info(struct ubus_context *ctx, struct ubus_object *obj,
		       struct ubus_request_data *req, const char *method,
		       struct blob_attr *msg)
{
	struct usteer_remote_node *rn;

	blob_buf_init(&b, 0);

	for_each_remote_node(rn)
		usteer_dump_node(&b, &rn->node);

	ubus_send_reply(ctx, req, b.head);

	return 0;
}

static const char *usteer_get_roam_sm_name(enum roam_trigger_state state)
{
	switch (state) {
		case ROAM_TRIGGER_IDLE:
			return "ROAM_TRIGGER_IDLE";
		case ROAM_TRIGGER_SCAN:
			return "ROAM_TRIGGER_SCAN";
		case ROAM_TRIGGER_SCAN_DONE:
			return "ROAM_TRIGGER_SCAN_DONE";
	}
	return "N/A";
}

static int
usteer_ubus_get_connected_clients(struct ubus_context *ctx, struct ubus_object *obj,
				  struct ubus_request_data *req, const char *method,
				  struct blob_attr *msg)
{
	struct usteer_beacon_request *request;
	struct usteer_measurement_report *mr;
	struct usteer_node *node;
	struct sta_info *si;
	void *n, *s, *t, *a;
	unsigned int beacon_request_count;

	blob_buf_init(&b, 0);

	for_each_local_node(node) {
		n = blobmsg_open_table(&b, usteer_node_name(node));

		list_for_each_entry(si, &node->sta_info, node_list) {
			if (si->connected != STA_CONNECTED)
				continue;

			beacon_request_count = 0;
			list_for_each_entry(request, &si->sta->beacon_requests, list)
				beacon_request_count++;

			s = blobmsg_open_table_mac(&b, si->sta->addr);
			blobmsg_add_u32(&b, "signal", si->signal);
			blobmsg_add_u64(&b, "created", current_time - si->created);
			blobmsg_add_u64(&b, "connected", current_time - si->connected_since);

			t = blobmsg_open_table(&b, "snr-kick");
			blobmsg_add_u32(&b, "seen-below", si->below_min_snr);
			blobmsg_close_table(&b, t);

			t = blobmsg_open_table(&b, "roam-state-machine");
			blobmsg_add_string(&b, "state",usteer_get_roam_sm_name(si->roam_state));
			blobmsg_add_u32(&b, "tries", si->roam_tries);
			blobmsg_add_u64(&b, "event", si->roam_event ? current_time - si->roam_event : 0);
			blobmsg_add_u32(&b, "kick-count", si->kick_count);
			blobmsg_add_u64(&b, "last-kick", si->roam_kick ? current_time - si->roam_kick : 0);
			blobmsg_add_u64(&b, "scan_start", si->roam_scan_start ? current_time - si->roam_scan_start : 0);
			blobmsg_add_u32(&b, "beacon-request-count", beacon_request_count);
			blobmsg_add_u64(&b, "scan_timeout_start", si->roam_scan_timeout_start ? current_time - si->roam_scan_timeout_start : 0);
			blobmsg_close_table(&b, t);

			t = blobmsg_open_table(&b, "bss-transition-response");
			blobmsg_add_u32(&b, "status-code", si->bss_transition_response.status_code);
			blobmsg_add_u64(&b, "age", si->bss_transition_response.timestamp ? current_time - si->bss_transition_response.timestamp : 0);
			blobmsg_close_table(&b, t);

			/* Beacon measurement modes */
			a = blobmsg_open_array(&b, "beacon-measurement-modes");
			if (usteer_sta_supports_beacon_measurement_mode(si, BEACON_MEASUREMENT_PASSIVE))
				blobmsg_add_string(&b, "", "PASSIVE");
			if (usteer_sta_supports_beacon_measurement_mode(si, BEACON_MEASUREMENT_ACTIVE))
				blobmsg_add_string(&b, "", "ACTIVE");
			if (usteer_sta_supports_beacon_measurement_mode(si, BEACON_MEASUREMENT_TABLE))
				blobmsg_add_string(&b, "", "TABLE");
			blobmsg_close_array(&b, a);

			/* Link-Measurement support */
			blobmsg_add_u8(&b, "link-measurement", usteer_sta_supports_link_measurement(si));

			/* BSS-Transition support */
			blobmsg_add_u8(&b, "bss-transition-management", si->bss_transition);

			/* MBO support */
			blobmsg_add_u8(&b, "multi-band-operation", si->mbo);

			/* Measurements */
			a = blobmsg_open_array(&b, "measurements");
			list_for_each_entry(mr, &si->sta->measurements, sta_list) {
				t = blobmsg_open_table(&b, "");
				blobmsg_add_string(&b, "node", usteer_node_name(mr->node));
				blobmsg_add_u32(&b, "rcpi", mr->rcpi);
				blobmsg_add_u32(&b, "rsni", mr->rsni);
				blobmsg_add_u32(&b, "rssi", usteer_measurement_get_rssi(mr));
				blobmsg_add_u64(&b, "age", current_time - mr->timestamp);
				blobmsg_close_table(&b, t);
			}
			blobmsg_close_array(&b, a);

			/* Aggressiveness */
			blobmsg_add_u32(&b, "aggressiveness", si->sta->aggressiveness);

			blobmsg_close_table(&b, s);
		}

		blobmsg_close_table(&b, n);
	}

	ubus_send_reply(ctx, req, b.head);

	return 0;
}

enum {
	NODE_DATA_NODE,
	NODE_DATA_VALUES,
	__NODE_DATA_MAX,
};

static const struct blobmsg_policy set_node_data_policy[] = {
	[NODE_DATA_NODE] = { "node", BLOBMSG_TYPE_STRING },
	[NODE_DATA_VALUES] = { "data", BLOBMSG_TYPE_TABLE },
};

static const struct blobmsg_policy del_node_data_policy[] = {
	[NODE_DATA_NODE] = { "node", BLOBMSG_TYPE_STRING },
	[NODE_DATA_VALUES] = { "names", BLOBMSG_TYPE_ARRAY },
};

static int
usteer_ubus_update_node_data(struct ubus_context *ctx, struct ubus_object *obj,
			     struct ubus_request_data *req, const char *method,
			     struct blob_attr *msg)
{
	const struct blobmsg_policy *policy;
	struct blob_attr *tb[__NODE_DATA_MAX];
	struct usteer_local_node *ln;
	struct blob_attr *val;
	const char *name;
	bool delete;

	delete = !strncmp(method, "del", 3);
	policy = delete ? del_node_data_policy : set_node_data_policy;

	if (!msg || blobmsg_parse(policy, __NODE_DATA_MAX, tb, blob_data(msg), blob_len(msg)) ||
	    !tb[NODE_DATA_NODE] || !tb[NODE_DATA_VALUES])
		return UBUS_STATUS_INVALID_ARGUMENT;

	name = blobmsg_get_string(tb[NODE_DATA_NODE]);
	val = tb[NODE_DATA_VALUES];
	if (delete && blobmsg_check_array(val, BLOBMSG_TYPE_STRING) < 0)
		return UBUS_STATUS_INVALID_ARGUMENT;

	if (strcmp(name, "*") != 0) {
		ln = avl_find_element(&local_nodes, name, ln, node.avl);
		if (!ln)
			return UBUS_STATUS_NOT_FOUND;

		return usteer_node_update_data(&ln->node.node_info, &ln->node_info, val, delete) ?
			0 : UBUS_STATUS_UNKNOWN_ERROR;
	}

	return usteer_node_update_data(&host_info_blob, &host_info, val, delete) ?
		0 : UBUS_STATUS_UNKNOWN_ERROR;
}

static int
usteer_ubus_get_diagnostics(struct ubus_context *ctx, struct ubus_object *obj,
			   struct ubus_request_data *req, const char *method,
			   struct blob_attr *msg)
{
	/* Separate buffer: no config writes, timers, or hostapd calls. */
	struct blob_buf diag = {};
	blob_buf_init(&diag, 0);
	usteer_diag_dump(&diag);
	ubus_send_reply(ctx, req, diag.head);
	blob_buf_free(&diag);
	return 0;
}

static bool target_parse_mac(const char *s, uint8_t mac[6]);

enum { TQ_MAC, TQ_BSSID, TQ_LIMIT, TQ_UP, TQ_DOWN, TQ_REQUEST, TQ_MAX };
static const struct blobmsg_policy telemetry_policy[TQ_MAX] = {
	[TQ_MAC] = { "mac", BLOBMSG_TYPE_STRING },
	[TQ_BSSID] = { "bssid", BLOBMSG_TYPE_STRING },
	[TQ_LIMIT] = { "limit", BLOBMSG_TYPE_INT32 },
	[TQ_UP] = { "uplink_offset", BLOBMSG_TYPE_INT32 },
	[TQ_DOWN] = { "downlink_offset", BLOBMSG_TYPE_INT32 },
	[TQ_REQUEST] = { "request_offset", BLOBMSG_TYPE_INT32 },
};

static int
usteer_ubus_get_telemetry(struct ubus_context *ctx, struct ubus_object *obj,
			struct ubus_request_data *req, const char *method,
			struct blob_attr *msg)
{
	struct usteer_telemetry_response telemetry = {};
	struct blob_attr *tb[TQ_MAX] = {}, *cur;
	struct usteer_telemetry_query q = { .limit = USTEER_TELEMETRY_DEFAULT_LIMIT };
	bool seen[TQ_MAX] = {};
	unsigned int rem = 0, i;
	int ret;
	if (msg && blob_len(msg) &&
	    blobmsg_parse(telemetry_policy, TQ_MAX, tb, blob_data(msg), blob_len(msg)))
		return UBUS_STATUS_INVALID_ARGUMENT;
	if (msg) {
		blob_for_each_attr(cur, msg, rem) {
			if (!blobmsg_check_attr_len(cur, true, rem))
				return UBUS_STATUS_INVALID_ARGUMENT;
			for (i = 0; i < TQ_MAX; i++)
				if (!strcmp(blobmsg_name(cur), telemetry_policy[i].name))
					break;
			if (i == TQ_MAX || seen[i] || cur != tb[i] ||
			    blobmsg_type(cur) != telemetry_policy[i].type)
				return UBUS_STATUS_INVALID_ARGUMENT;
			seen[i] = true;
		}
		if (rem)
			return UBUS_STATUS_INVALID_ARGUMENT;
	}
	if (tb[TQ_MAC]) {
		if (!target_parse_mac(blobmsg_get_string(tb[TQ_MAC]), q.mac))
			return UBUS_STATUS_INVALID_ARGUMENT;
		q.filter_mac = true;
	}
	if (tb[TQ_BSSID]) {
		if (!target_parse_mac(blobmsg_get_string(tb[TQ_BSSID]), q.bssid))
			return UBUS_STATUS_INVALID_ARGUMENT;
		q.filter_bssid = true;
	}
	if (tb[TQ_LIMIT])
		q.limit = blobmsg_get_u32(tb[TQ_LIMIT]);
	if (!q.limit || q.limit > USTEER_TELEMETRY_MAX_LIMIT)
		return UBUS_STATUS_INVALID_ARGUMENT;
	if (tb[TQ_UP])
		q.uplink_offset = blobmsg_get_u32(tb[TQ_UP]);
	if (tb[TQ_DOWN])
		q.downlink_offset = blobmsg_get_u32(tb[TQ_DOWN]);
	if (tb[TQ_REQUEST])
		q.request_offset = blobmsg_get_u32(tb[TQ_REQUEST]);
	/* Reserve room for a next offset and reject signed-negative input. */
	if (q.uplink_offset > INT32_MAX - USTEER_TELEMETRY_MAX_LIMIT ||
	    q.downlink_offset > INT32_MAX - USTEER_TELEMETRY_MAX_LIMIT ||
	    q.request_offset > INT32_MAX - USTEER_TELEMETRY_MAX_LIMIT)
		return UBUS_STATUS_INVALID_ARGUMENT;
	if (!usteer_telemetry_build_response(&telemetry, current_time, &q)) {
		blob_buf_free(&telemetry.buf);
		return UBUS_STATUS_UNKNOWN_ERROR;
	}
	ret = ubus_send_reply(ctx, req, telemetry.buf.head);
	blob_buf_free(&telemetry.buf);
	return ret;
}

/* Strict MAC format for the new manual RPC. */
static bool target_parse_mac(const char *s, uint8_t mac[6])
{
	unsigned int i;
	if (!s || strlen(s) != 17)
		return false;
	for (i = 0; i < 6; i++) {
		int hi = usteer_hex_digit(s[3*i]), lo = usteer_hex_digit(s[3*i+1]);
		if (hi < 0 || lo < 0 || (i < 5 && s[3*i+2] != ':'))
			return false;
		mac[i] = (hi << 4) | lo;
	}
	return true;
}
static const struct blobmsg_policy target_policy[] = {
	{ "address", BLOBMSG_TYPE_STRING },
	{ "target_bssid", BLOBMSG_TYPE_STRING },
};

static int usteer_ubus_measure_target(struct ubus_context *ctx, struct ubus_object *obj,
	struct ubus_request_data *req, const char *method, struct blob_attr *msg)
{
	struct blob_attr *tb[2], *cur;
	struct sta *sta;
	struct sta_info *si, *source = NULL;
	struct usteer_node *node, *target = NULL;
	uint8_t mac[6], dest[6];
	uint64_t id = 0;
	unsigned int rem, n = 0;
	int ret;
	struct blob_buf reply = {};
	if (!msg || blobmsg_parse(target_policy, 2, tb, blob_data(msg), blob_len(msg)) ||
	    !tb[0] || !tb[1])
		return UBUS_STATUS_INVALID_ARGUMENT;
	blob_for_each_attr(cur, msg, rem) {
		if (!blobmsg_check_attr_len(cur, true, rem) || (cur != tb[0] && cur != tb[1]))
			return UBUS_STATUS_INVALID_ARGUMENT;
		n++;
	}
	if (rem || n != 2 || !target_parse_mac(blobmsg_get_string(tb[0]), mac) ||
	    !target_parse_mac(blobmsg_get_string(tb[1]), dest))
		return UBUS_STATUS_INVALID_ARGUMENT;
	if (!config.target_measurement_enabled)
		return UBUS_STATUS_PERMISSION_DENIED;
	sta = usteer_sta_get(mac, false);
	if (!sta)
		return UBUS_STATUS_NOT_FOUND;
	list_for_each_entry(si, &sta->nodes, list) {
		if (si->node->type != NODE_TYPE_LOCAL || si->connected != STA_CONNECTED)
			continue;
		if (source)
			return UBUS_STATUS_INVALID_ARGUMENT;
		source = si;
	}
	for_each_local_node(node) {
		if (memcmp(node->bssid, dest, 6))
			continue;
		if (target)
			return UBUS_STATUS_INVALID_ARGUMENT;
		target = node;
	}
	if (!source || !target)
		return UBUS_STATUS_NOT_FOUND;
	usteer_update_time();
	ret = usteer_ubus_target_measurement(source, target, &id);
	if (ret)
		return ret;
	blob_buf_init(&reply, 0);
	blobmsg_add_u64(&reply, "request_id", id);
	blobmsg_add_string(&reply, "status", "rpc_accepted_not_delivery");
	ubus_send_reply(ctx, req, reply.head);
	blob_buf_free(&reply);
	return 0;
}

static const struct ubus_method usteer_methods[] = {
	UBUS_METHOD("measure_target", usteer_ubus_measure_target, target_policy),
	UBUS_METHOD("get_telemetry", usteer_ubus_get_telemetry, telemetry_policy),
	UBUS_METHOD_NOARG("get_diagnostics", usteer_ubus_get_diagnostics),
	UBUS_METHOD_NOARG("local_info", usteer_ubus_local_info),
	UBUS_METHOD_NOARG("remote_hosts", usteer_ubus_remote_hosts),
	UBUS_METHOD_NOARG("remote_info", usteer_ubus_remote_info),
	UBUS_METHOD_NOARG("connected_clients", usteer_ubus_get_connected_clients),
	UBUS_METHOD_NOARG("get_clients", usteer_ubus_get_clients),
	UBUS_METHOD("get_client_info", usteer_ubus_get_client_info, client_arg),
	UBUS_METHOD_NOARG("get_config", usteer_ubus_get_config),
	UBUS_METHOD("set_config", usteer_ubus_set_config, config_policy),
	UBUS_METHOD("update_config", usteer_ubus_set_config, config_policy),
	UBUS_METHOD("set_node_data", usteer_ubus_update_node_data, set_node_data_policy),
	UBUS_METHOD("delete_node_data", usteer_ubus_update_node_data, del_node_data_policy),
};

static struct ubus_object_type usteer_obj_type =
	UBUS_OBJECT_TYPE("usteer", usteer_methods);

struct ubus_object usteer_obj = {
	.name = "usteer",
	.type = &usteer_obj_type,
	.methods = usteer_methods,
	.n_methods = ARRAY_SIZE(usteer_methods),
};

static bool
usteer_add_nr_entry(struct usteer_node *ln, struct usteer_node *node)
{
	struct blobmsg_policy policy[3] = {
		{ .type = BLOBMSG_TYPE_STRING },
		{ .type = BLOBMSG_TYPE_STRING },
		{ .type = BLOBMSG_TYPE_STRING },
	};
	struct blob_attr *tb[3];

	if (ln == node || node->disabled || !node->rrm_nr)
		return false;

	if (strcmp(ln->ssid, node->ssid) != 0)
		return false;

	if (!usteer_policy_node_below_max_assoc(node))
		return false;

	if (blobmsg_check_array(node->rrm_nr, BLOBMSG_TYPE_STRING) != 3 ||
	    blobmsg_parse_array(policy, ARRAY_SIZE(tb), tb,
				blobmsg_data(node->rrm_nr),
				blobmsg_data_len(node->rrm_nr)) ||
	    !tb[2] || !*blobmsg_get_string(tb[2]))
		return false;

	blobmsg_add_field(&b, BLOBMSG_TYPE_STRING, "",
			  blobmsg_data(tb[2]),
			  blobmsg_data_len(tb[2]));
	
	return true;
}

static bool
usteer_ubus_disassoc_add_neighbor(struct sta_info *si, struct usteer_node *node)
{
	void *c;

	bool added;
	c = blobmsg_open_array(&b, "neighbors");
	added = config.max_neighbor_reports && usteer_add_nr_entry(si->node, node);
	blobmsg_close_array(&b, c);
	return added;
}

static void
usteer_ubus_disassoc_add_neighbors(struct sta_info *si)
{
	struct usteer_node *node, *last_remote_neighbor = NULL;
	int i = 0;
	void *c;

	c = blobmsg_open_array(&b, "neighbors");
	for_each_local_node(node) {
		if (i >= config.max_neighbor_reports)
			break;
		if (si->node == node)
			continue;
		if (usteer_add_nr_entry(si->node, node))
			i++;
	}

	while (i < config.max_neighbor_reports) {
		node = usteer_node_get_next_neighbor(si->node, last_remote_neighbor);
		if (!node) {
			/* No more nodes available */
			break;
		}

		last_remote_neighbor = node;
		if (usteer_add_nr_entry(si->node, node))
			i++;
	}
	blobmsg_close_array(&b, c);
}

int usteer_ubus_bss_transition_request(struct sta_info *si,
                                       uint8_t dialog_token,
                                       bool disassoc_imminent,
                                       uint32_t disassoc_timer,
                                       bool abridged,
                                       uint8_t validity_period,
                                       struct usteer_node *target_node)
{
	struct usteer_local_node *ln = container_of(si->node, struct usteer_local_node, node);

	blob_buf_init(&b, 0);
	blobmsg_printf(&b, "addr", MAC_ADDR_FMT, MAC_ADDR_DATA(si->sta->addr));
	blobmsg_add_u32(&b, "dialog_token", dialog_token);
	blobmsg_add_u8(&b, "disassociation_imminent", disassoc_imminent);
	if (disassoc_imminent) {
		blobmsg_add_u32(&b, "disassociation_timer", disassoc_timer);
		blobmsg_add_u32(&b, "reassoc_delay", config.reassociation_delay);
	}
	blobmsg_add_u8(&b, "abridged", abridged);
	blobmsg_add_u32(&b, "validity_period", validity_period);
	blobmsg_add_u32(&b, "mbo_reason", 5);

	if (!target_node) {
		/* Add all known neighbors if no specific target set */
		MSG(VERBOSE, "roaming station " MAC_ADDR_FMT " without target\n", MAC_ADDR_DATA(si->sta->addr));
		usteer_ubus_disassoc_add_neighbors(si);
	} else {
		MSG(VERBOSE, "roaming station " MAC_ADDR_FMT " to " MAC_ADDR_FMT " (%s) disassociation timer %u, signal %d\n", MAC_ADDR_DATA(si->sta->addr), MAC_ADDR_DATA(target_node->bssid), usteer_node_name(target_node), disassoc_timer, si->signal);
		if (!usteer_ubus_disassoc_add_neighbor(si, target_node)) {
			usteer_diag_record(si, DIAG_NO_CANDIDATE, UBUS_STATUS_NOT_FOUND);
			return UBUS_STATUS_NOT_FOUND;
		}
	}
	int ret = ubus_invoke(ubus_ctx, ln->obj_id, "bss_transition_request", b.head, NULL, 0, 100);
	usteer_diag_record(si, target_node ? DIAG_ROAM_REQUEST : DIAG_QUERY_REPLY, ret);
	return ret;
}

int usteer_ubus_band_steering_request(struct sta_info *si,
                                      uint8_t dialog_token,
                                      bool disassoc_imminent,
                                      uint32_t disassoc_timer,
                                      bool abridged,
                                      uint8_t validity_period)
{
	struct usteer_local_node *ln = container_of(si->node, struct usteer_local_node, node);
	struct usteer_node *node;
	unsigned int count = 0;
	void *c;

	blob_buf_init(&b, 0);
	blobmsg_printf(&b, "addr", MAC_ADDR_FMT, MAC_ADDR_DATA(si->sta->addr));
	blobmsg_add_u32(&b, "dialog_token", dialog_token);
	blobmsg_add_u8(&b, "disassociation_imminent", disassoc_imminent);
	if (disassoc_imminent) {
		blobmsg_add_u32(&b, "disassociation_timer", disassoc_timer);
		blobmsg_add_u32(&b, "reassoc_delay", config.reassociation_delay);
	}
	blobmsg_add_u8(&b, "abridged", abridged);
	blobmsg_add_u32(&b, "validity_period", validity_period);
	blobmsg_add_u32(&b, "mbo_reason", 5);

	c = blobmsg_open_array(&b, "neighbors");
	for_each_local_node(node) {
		if (!usteer_band_steering_is_target(ln, node))
			continue;
	
		if (count >= config.max_neighbor_reports)
			break;
		if (!usteer_add_nr_entry(si->node, node))
			continue;
		count++;
		MSG(DEBUG, "band steering station " MAC_ADDR_FMT " adding neighbor " MAC_ADDR_FMT " (%s)\n", MAC_ADDR_DATA(si->sta->addr), MAC_ADDR_DATA(node->bssid), usteer_node_name(node));
	}
	blobmsg_close_array(&b, c);
	if (count) {
		MSG(VERBOSE, "band steering station " MAC_ADDR_FMT " disassociation timer %u, signal %d\n", MAC_ADDR_DATA(si->sta->addr), disassoc_timer, si->signal);
		int ret = ubus_invoke(ubus_ctx, ln->obj_id, "bss_transition_request", b.head, NULL, 0, 100);
		usteer_diag_record(si, DIAG_BAND_REQUEST, ret);
		return ret;
	} else
		MSG(VERBOSE, "band steering no targets found for station " MAC_ADDR_FMT "\n", MAC_ADDR_DATA(si->sta->addr));
	usteer_diag_record(si, DIAG_NO_CANDIDATE, UBUS_STATUS_NOT_FOUND);
	return UBUS_STATUS_NOT_FOUND;
}

int usteer_ubus_trigger_link_measurement(struct sta_info *si)
{
	struct usteer_local_node *ln = container_of(si->node, struct usteer_local_node, node);
	uint64_t request_id;
	int ret;

	if (!usteer_sta_supports_link_measurement(si))
		return 0;

	blob_buf_init(&b, 0);
	blobmsg_printf(&b, "addr", MAC_ADDR_FMT, MAC_ADDR_DATA(si->sta->addr));
	blobmsg_add_u32(&b, "tx-power-used", 5);
	blobmsg_add_u32(&b, "tx-power-max", 10);
	request_id = usteer_request_begin(MEAS_SOURCE_LINK, si->sta->addr, si->node->bssid,
		NULL, 0, 0, 0, 0, current_time);
	ret = ubus_invoke(ubus_ctx, ln->obj_id, "link_measurement_req", b.head, NULL, 0, 100);
	usteer_request_finish(request_id, ret);
	return ret;
}

int
usteer_ubus_beacon_request(struct sta *sta,
			   struct usteer_beacon_request *request)
{
	int ret;
	uint64_t request_id = 0;
	struct usteer_node *node;

	blob_buf_init(&b, 0);
	blobmsg_printf(&b, "addr", MAC_ADDR_FMT, MAC_ADDR_DATA(sta->addr));
	blobmsg_add_string(&b, "ssid", request->ssid);
	blobmsg_add_u32(&b, "mode", request->mode);
	blobmsg_add_u32(&b, "duration", config.roam_scan_interval / 100);
	blobmsg_add_u32(&b, "channel", request->channel);
	blobmsg_add_u32(&b, "op_class", request->op_class);

	/* Record beacon correlation only for a still-known source local BSS,
	 * avoiding the attribution of stale requests to another interface. */
	for_each_local_node(node) {
		struct usteer_local_node *ln =
			container_of(node, struct usteer_local_node, node);
		if (ln->obj_id != request->obj_id)
			continue;
		request_id = usteer_request_begin(MEAS_SOURCE_BEACON,
			sta->addr, node->bssid, request->ssid, request->mode,
			request->op_class, request->channel,
			config.roam_scan_interval / 100, current_time);
		break;
	}

	ret = ubus_invoke(ubus_ctx, request->obj_id, "rrm_beacon_req",
			  b.head, NULL, 0, 100);
	if (request_id)
		usteer_request_finish(request_id, ret);
	if (ret)
		MSG(DEBUG, "Failed to send beacon request for SSID %s on channel %d (ubus error %d)\n",
		    request->ssid, request->channel, ret);

	return ret;
}

/* Use global operating classes for the primary 20 MHz channel; do not
 * use the AP's wider-band center-channel class as a primary channel class.
 * Deliberately limited to 2.4 GHz ch1-13 and common non-DFS 5 GHz channels. */
static int target_primary_class(const struct usteer_node *node)
{
	int ch = node->channel;
	if (ch >= 1 && ch <= 13 && node->freq == 2407 + 5 * ch)
		return 81;
	if (ch >= 36 && ch <= 48 && ch % 4 == 0 && node->freq == 5000 + 5 * ch)
		return 115;
	if (ch >= 149 && ch <= 161 && (ch - 149) % 4 == 0 && node->freq == 5000 + 5 * ch)
		return 124;
	if (ch == 165 && node->freq == 5825)
		return 125;
	return 0;
}

int usteer_ubus_target_measurement(struct sta_info *si, struct usteer_node *target, uint64_t *id)
{
	struct usteer_local_node *ln;
	struct blob_buf request = {};
	static const uint8_t zero[6] = {0};
	uint32_t mode, duration;
	int op_class, source_class, ret;
	*id = 0;
	if (!config.target_measurement_enabled || !config.local_mode ||
	    config.roam_scan_snr || config.roam_trigger_snr)
		return UBUS_STATUS_PERMISSION_DENIED;
	if (!si || !target || si->connected != STA_CONNECTED || si->roam_state != ROAM_TRIGGER_IDLE ||
	    si->node->type != NODE_TYPE_LOCAL || target->type != NODE_TYPE_LOCAL ||
	    si->node->disabled || target->disabled || si->node == target ||
	    !si->node->ssid[0] || strcmp(si->node->ssid, target->ssid) ||
	    !memcmp(si->node->bssid, target->bssid, 6) ||
	    !memcmp(si->node->bssid, zero, 6) || !memcmp(target->bssid, zero, 6) ||
	    (si->node->bssid[0] & 1) || (target->bssid[0] & 1))
		return UBUS_STATUS_INVALID_ARGUMENT;
	source_class = target_primary_class(si->node);
	op_class = target_primary_class(target);
	if (!source_class || !op_class || (source_class == 81) == (op_class == 81))
		return UBUS_STATUS_NOT_SUPPORTED;
	ln = container_of(si->node, struct usteer_local_node, node);
	if (!ln->obj_id)
		return UBUS_STATUS_NOT_FOUND;
	if (usteer_sta_supports_beacon_measurement_mode(si, BEACON_MEASUREMENT_ACTIVE)) {
		mode = BEACON_MEASUREMENT_ACTIVE; duration = 30;
	} else if (usteer_sta_supports_beacon_measurement_mode(si, BEACON_MEASUREMENT_PASSIVE)) {
		mode = BEACON_MEASUREMENT_PASSIVE; duration = 110;
	} else if (usteer_sta_supports_beacon_measurement_mode(si, BEACON_MEASUREMENT_TABLE)) {
		mode = BEACON_MEASUREMENT_TABLE; duration = 0;
	} else {
		return UBUS_STATUS_NOT_SUPPORTED;
	}
	/* current_time is the daemon's monotonic clock; the RPC handler refreshes it below. */
	*id = usteer_request_begin_target(si->sta->addr, si->node->bssid, target->bssid,
		target->ssid, mode, op_class, target->channel, duration, current_time);
	if (!*id)
		return UBUS_STATUS_PERMISSION_DENIED;
	blob_buf_init(&request, 0);
	blobmsg_printf(&request, "addr", MAC_ADDR_FMT, MAC_ADDR_DATA(si->sta->addr));
	blobmsg_printf(&request, "bssid", MAC_ADDR_FMT, MAC_ADDR_DATA(target->bssid));
	blobmsg_add_string(&request, "ssid", target->ssid);
	blobmsg_add_u32(&request, "mode", mode);
	blobmsg_add_u32(&request, "op_class", op_class);
	blobmsg_add_u32(&request, "channel", target->channel);
	blobmsg_add_u32(&request, "duration", duration);
	ret = ubus_invoke(ubus_ctx, ln->obj_id, "rrm_beacon_req", request.head, NULL, 0, 100);
	blob_buf_free(&request);
	usteer_request_finish(*id, ret);
	return ret;
}

void usteer_ubus_kick_client(struct sta_info *si, uint32_t kick_reason_code)
{
	struct usteer_local_node *ln = container_of(si->node, struct usteer_local_node, node);
	uint64_t epoch = si->association_epoch;
	int ret;

	if (!usteer_assoc_unchanged(si, epoch))
		return;
	blob_buf_init(&b, 0);
	blobmsg_printf(&b, "addr", MAC_ADDR_FMT, MAC_ADDR_DATA(si->sta->addr));
	blobmsg_add_u32(&b, "reason", kick_reason_code);
	blobmsg_add_u8(&b, "deauth", 1);
	ret = ubus_invoke(ubus_ctx, ln->obj_id, "del_client", b.head, NULL, 0, 100);
	if (!usteer_assoc_unchanged(si, epoch))
		return;
	/* A failed RPC is not evidence of a disconnect. Consume an armed
	 * delayed kick rather than repeating that old decision every tick. */
	if (ret) {
		usteer_pending_kick_cancel(si);
		return;
	}
	usteer_sta_disconnected(si);
	si->kick_count++;
	si->roam_kick = current_time;
}

void usteer_ubus_init(struct ubus_context *ctx)
{
	ubus_add_object(ctx, &usteer_obj);
}
