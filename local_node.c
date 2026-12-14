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
#ifdef linux
#include <netinet/ether.h>
#endif
#include <net/if.h>
#include <stdlib.h>

#include <libubox/avl-cmp.h>
#include <libubox/blobmsg_json.h>
#include "usteer.h"
#include "node.h"
#include "steering_safety.h"
#include "core_safety.h"
#ifdef USTEER_OBSERVER_LAB
#include "observer/coverage.h"
#include "observer/daemon_lifetime.h"
#include "observer/request.h"
#include "observer/discovery.h"
#include "observer/completed.h"
#include "observer/scope.h"
#include <time.h>
/* Default disabled; only the explicit lab main or fixture enables this. */
static struct obs_coverage observer_coverage;
static struct obs_req_pool observer_requests;
static struct obs_discovery observer_discovery;
static struct obs_completed_pool observer_completed;
static struct obs_scope_config observer_expected;
static struct obs_scope_mapping observer_mapping;
bool obs_daemon_collection_ready(uint64_t ap)
{
	if (!ap || !obs_daemon_ready() || !observer_coverage.enabled ||
	    observer_coverage.active || observer_requests.blocked)
		return false;
	for (unsigned int i=0;i<OBS_LIFE_AP_MAX;++i)
		if (observer_requests.slots[i].ticket &&
		    observer_requests.slots[i].binding.ap==ap)
			return false;
	return true;
}
bool obs_daemon_scope_configure(const char *text)
{
	if (obs_daemon_ready()) return false;
	return obs_scope_parse(&observer_expected,text);
}
void obs_daemon_scope_boundary(void)
{
	/* Startup may legitimately advance the gap before initial mapping.
	 * Never rebind a previously mapped scope on a later observation. */
	if (observer_mapping.bound)
		obs_scope_revoke(&observer_mapping);
}
static void observer_discovery_lost(void)
{
	obs_discovery_invalidate(&observer_discovery);
	if (observer_expected.configured) obs_scope_revoke(&observer_mapping);
	obs_daemon_discovery_lost();
}

/* A collection receipt clock, separate from RF acquisition and legacy time. */
static uint64_t observer_now(void)
{
	struct timespec ts;
	if (clock_gettime(CLOCK_MONOTONIC, &ts) || ts.tv_sec < 0 ||
	    ts.tv_nsec < 0 || ts.tv_nsec >= 1000000000L ||
	    (uint64_t)ts.tv_sec > (UINT64_MAX - 999) / 1000)
		return 0;
	return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
bool obs_daemon_scope_mapped(void)
{
	return obs_scope_current(&observer_mapping,&observer_discovery,
		obs_daemon_session(),usteer_policy_config_generation,obs_daemon_gap_token(),observer_now());
}
static void observer_scope_bind(void)
{
	struct obs_scope_seen seen[OBS_LIFE_AP_MAX];
	struct usteer_node *node;
	unsigned int n=0;
	if (!observer_expected.configured || observer_mapping.blocked) return;
	avl_for_each_element(&local_nodes,node,avl) {
		struct usteer_local_node *ln=container_of(node,struct usteer_local_node,node);
		if (n==OBS_LIFE_AP_MAX) {
			obs_scope_revoke(&observer_mapping);
			obs_daemon_discovery_lost();
			return;
		}
		seen[n++]=(struct obs_scope_seen){.name=usteer_node_name(node),
			.ap=node->observer_id,.peer=ln->obj_id,.enabled=!node->disabled,
			.subscribed=ln->observer_subscribed};
	}
	if (!obs_scope_bind(&observer_mapping,&observer_expected,&observer_discovery,
		seen,n,obs_daemon_session(),usteer_policy_config_generation,obs_daemon_gap_token(),observer_now()))
		obs_daemon_discovery_lost();
}
static struct obs_req_binding observer_binding(struct usteer_local_node *ln)
{
	return (struct obs_req_binding){
		.session = obs_daemon_session(), .ap = ln->node.observer_id,
		.context = ln->node.disabled ? 0 : ln->node.telemetry_context,
		.config = usteer_policy_config_generation, .gap = obs_daemon_gap_token(),
		.peer = ln->req.peer == ln->obj_id ? ln->obj_id : 0, .seq = ln->req.seq,
	};
}
static struct obs_completed_fence observer_capture_fence(struct usteer_local_node *ln)
{
	return (struct obs_completed_fence){
		.session = obs_daemon_session(), .ap = ln->node.observer_id,
		.context = ln->node.disabled ? 0 : ln->node.telemetry_context,
		.config = usteer_policy_config_generation, .gap = obs_daemon_gap_token(),
		.revision = obs_daemon_revision(), .peer = ln->obj_id,
		.frequency = ln->node.freq,
	};
}
static void observer_record_completed(struct usteer_local_node *ln,
	const struct obs_req_stage *stage, uint64_t completed_ms)
{
	struct obs_life_entry rows[OBS_COMPLETED_ROWS];
	struct obs_completed_fence f = observer_capture_fence(ln);
	if (stage->count > OBS_COMPLETED_ROWS)
		return; /* cannot publish this count; legacy outcome unchanged */
	for (unsigned int i = 0; i < stage->count; ++i)
		if (!obs_daemon_read(f.session, stage->ids[i], &rows[i]))
			return;
	(void)obs_completed_record(&observer_completed, stage, f, completed_ms, rows);
}
void obs_daemon_coverage_set(bool enabled)
{
	obs_coverage_enable(&observer_coverage, enabled && obs_daemon_ready());
	if (!enabled) {
		obs_req_stop(&observer_requests);
		obs_completed_clear(&observer_completed);
		observer_discovery_lost();
		obs_daemon_gap();
	}
}
/* A single lab process owns one ubus transport. Do not change the existing
 * library callback's behavior. libubus flushes pending requests before
 * invoking connection_lost; no publication is wired at that boundary. */
static void (*observer_previous_loss)(struct ubus_context *);
static void observer_transport_lost(struct ubus_context *ctx)
{
	obs_daemon_coverage_set(false);
	obs_daemon_stop();
	observer_previous_loss(ctx);
}
bool obs_daemon_transport_attach(struct ubus_context *ctx)
{
	if (!obs_daemon_ready() || !ctx || !ctx->connection_lost ||
	    observer_previous_loss || ctx->connection_lost == observer_transport_lost)
		return false;
	observer_previous_loss = ctx->connection_lost;
	ctx->connection_lost = observer_transport_lost;
	return true;
}
#endif

#define USTEER_BTM_QUERY_LIMIT 32U

AVL_TREE(local_nodes, avl_strcmp, false, NULL);
static struct blob_buf b;
static char *node_up_script;

static void
usteer_local_node_state_reset(struct usteer_local_node *ln)
{
#ifdef USTEER_OBSERVER_LAB
	if (obs_req_cancel(&observer_requests, ln->node.observer_id))
		obs_daemon_gap();
#endif
	/* A start timer may be pending while req_state is still IDLE. */
	uloop_timeout_cancel(&ln->req_timer);
	if (ln->req_state != REQ_IDLE)
		ubus_abort_request(ubus_ctx, &ln->req);
	ln->req_state = REQ_IDLE;
}

/* Invalidate without freeing entries: a synchronous ubus call may be
 * traversing the query list when configuration is updated. */
static uint64_t btm_config_generation;

void usteer_local_node_invalidate_btm_queries(void)
{
	btm_config_generation++;
}

static void
usteer_local_node_pending_bss_tm_free(struct usteer_local_node *ln)
{
	struct usteer_bss_tm_query *query, *tmp;

	list_for_each_entry_safe(query, tmp, &ln->bss_tm_queries, list) {
		list_del(&query->list);
		free(query);
	}
}

static void
usteer_free_node(struct ubus_context *ctx, struct usteer_local_node *ln)
{
	struct usteer_node_handler *h;
#ifdef USTEER_OBSERVER_LAB
	observer_discovery_lost();
	obs_completed_forget(&observer_completed, ln->node.observer_id);
	/* Revoke before any destructor callback. Remove parent after children. */
	obs_daemon_gap();
	obs_coverage_reject(&observer_coverage);
#endif

	list_for_each_entry(h, &node_handlers, list) {
		if (!h->free_node)
			continue;
		h->free_node(&ln->node);
	}

	usteer_telemetry_context_changed(&ln->node);
	usteer_local_node_pending_bss_tm_free(ln);
	usteer_local_node_state_reset(ln);
	usteer_sta_node_cleanup(&ln->node);
#ifdef USTEER_OBSERVER_LAB
	obs_daemon_remove(OBS_LIFE_AP, &ln->node.observer_id);
#endif
	usteer_measurement_report_node_cleanup(&ln->node);
	uloop_timeout_cancel(&ln->update);
	uloop_timeout_cancel(&ln->bss_tm_queries_timeout);
	avl_delete(&local_nodes, &ln->node.avl);
	ubus_unregister_subscriber(ctx, &ln->ev);
	kvlist_free(&ln->node_info);
	free(ln->node.node_info);
	free(ln);
}

struct usteer_local_node *usteer_local_node_by_bssid(uint8_t *bssid) {
	struct usteer_local_node *ln;
	struct usteer_node *n;

	for_each_local_node(n) {
		ln = container_of(n, struct usteer_local_node, node);
		if (!memcmp(n->bssid, bssid, 6))
			return ln;
	}

	return NULL;
}

static void
usteer_handle_remove(struct ubus_context *ctx, struct ubus_subscriber *s,
		    uint32_t id)
{
	struct usteer_local_node *ln = container_of(s, struct usteer_local_node, ev);

	usteer_free_node(ctx, ln);
}

static int
usteer_handle_bss_tm_query(struct usteer_local_node *ln, struct blob_attr *msg)
{
	enum {
		BSS_TM_QUERY_ADDRESS,
		BSS_TM_QUERY_DIALOG_TOKEN,
		BSS_TM_QUERY_CANDIDATE_LIST,
		__BSS_TM_QUERY_MAX
	};
	struct blobmsg_policy policy[__BSS_TM_QUERY_MAX] = {
		[BSS_TM_QUERY_ADDRESS] = { .name = "address", .type = BLOBMSG_TYPE_STRING },
		[BSS_TM_QUERY_DIALOG_TOKEN] = { .name = "dialog-token", .type = BLOBMSG_TYPE_INT8 },
		[BSS_TM_QUERY_CANDIDATE_LIST] = { .name = "candidate-list", .type = BLOBMSG_TYPE_STRING },
	};
	struct blob_attr *tb[__BSS_TM_QUERY_MAX];
	struct usteer_bss_tm_query *query, *pending;
	unsigned int count = 0;
	uint8_t *sta_addr;

	if (config.suppress_btm_query_replies)
		return 0;

	if (!msg || !usteer_parse_fields(policy, __BSS_TM_QUERY_MAX, tb, blob_data(msg), blob_len(msg)))
		return 0;

	if (!tb[BSS_TM_QUERY_ADDRESS] || !tb[BSS_TM_QUERY_DIALOG_TOKEN])
		return 0;

	sta_addr = (uint8_t *) ether_aton(blobmsg_get_string(tb[BSS_TM_QUERY_ADDRESS]));
	if (!sta_addr)
		return 0;
	list_for_each_entry(pending, &ln->bss_tm_queries, list) {
		if (pending->config_generation == btm_config_generation &&
		    !memcmp(pending->sta_addr, sta_addr, 6) &&
		    pending->dialog_token == blobmsg_get_u8(tb[BSS_TM_QUERY_DIALOG_TOKEN]))
			return 1; /* Same pending query: do not enqueue twice. */
		if (++count >= USTEER_BTM_QUERY_LIMIT)
			return 0;
	}
	query = calloc(1, sizeof(*query));
	if (!query)
		return 0;
	query->dialog_token = blobmsg_get_u8(tb[BSS_TM_QUERY_DIALOG_TOKEN]);
	query->config_generation = btm_config_generation;
	memcpy(query->sta_addr, sta_addr, 6);

	list_add(&query->list, &ln->bss_tm_queries);
	if (!ln->bss_tm_queries_timeout.pending)
		uloop_timeout_set(&ln->bss_tm_queries_timeout, 1);

	return 1;
}

static int
usteer_handle_bss_tm_response(struct usteer_local_node *ln, struct blob_attr *msg)
{
	enum {
		BSS_TM_RESPONSE_ADDRESS,
		BSS_TM_RESPONSE_STATUS_CODE,
		__BSS_TM_RESPONSE_MAX
	};
	struct blobmsg_policy policy[__BSS_TM_RESPONSE_MAX] = {
		[BSS_TM_RESPONSE_ADDRESS] = { .name = "address", .type = BLOBMSG_TYPE_STRING },
		[BSS_TM_RESPONSE_STATUS_CODE] = { .name = "status-code", .type = BLOBMSG_TYPE_INT8 },
	};
	struct blob_attr *tb[__BSS_TM_RESPONSE_MAX];
	struct sta_info *si;
	struct sta *sta;
	uint8_t *sta_addr;

	if (!msg || !usteer_parse_fields(policy, __BSS_TM_RESPONSE_MAX, tb, blob_data(msg), blob_len(msg)))
		return 0;

	if (!tb[BSS_TM_RESPONSE_ADDRESS] || !tb[BSS_TM_RESPONSE_STATUS_CODE])
		return 0;

	sta_addr = (uint8_t *) ether_aton(blobmsg_get_string(tb[BSS_TM_RESPONSE_ADDRESS]));
	if (!sta_addr)
		return 0;

	sta = usteer_sta_get(sta_addr, false);
	if (!sta)
		return 0;

	si = usteer_sta_info_get(sta, &ln->node, false);
	if (!si)
		return 0;

	si->bss_transition_response.status_code = blobmsg_get_u8(tb[BSS_TM_RESPONSE_STATUS_CODE]);
	si->bss_transition_response.timestamp = current_time;
	usteer_diag_record(si, DIAG_RESPONSE, si->bss_transition_response.status_code);

	if (si->bss_transition_response.status_code && si->kick_time && si->sta->aggressiveness) {
		/* Revoke the entire pending authorization on BTM refusal. */
		usteer_pending_kick_cancel(si);
		MSG(VERBOSE, "Kick canceled because transition rejected by station " MAC_ADDR_FMT "\n", MAC_ADDR_DATA(si->sta->addr));
	}

	return 0;
}

static int
usteer_local_node_handle_beacon_report(struct usteer_local_node *ln, struct blob_attr *msg)
{
	enum {
		BR_ADDRESS,
		BR_BSSID,
		BR_RCPI,
		BR_RSNI,
		__BR_MAX
	};
	struct blobmsg_policy policy[__BR_MAX] = {
		[BR_ADDRESS] = { .name = "address", .type = BLOBMSG_TYPE_STRING },
		[BR_BSSID] = { .name = "bssid", .type = BLOBMSG_TYPE_STRING },
		[BR_RCPI] = { .name = "rcpi", .type = BLOBMSG_TYPE_INT16 },
		[BR_RSNI] = { .name = "rsni", .type = BLOBMSG_TYPE_INT16 },
	};
	struct blob_attr *tb[__BR_MAX];
	struct usteer_report_metadata metadata;
	struct usteer_node *node;
	uint8_t *addr;
	struct sta *sta;

	if (!msg || !usteer_parse_fields(policy, __BR_MAX, tb, blob_data(msg), blob_len(msg)))
		return 0;
	if (!tb[BR_ADDRESS] || !tb[BR_BSSID] || !tb[BR_RCPI] || !tb[BR_RSNI])
		return 0;

	addr = (uint8_t *) ether_aton(blobmsg_get_string(tb[BR_ADDRESS]));
	if (!addr)
		return 0;

	sta = usteer_sta_get(addr, false);
	if (!sta)
		return 0;

	addr = (uint8_t *) ether_aton(blobmsg_get_string(tb[BR_BSSID]));
	if (!addr)
		return 0;

	node = usteer_node_by_bssid(addr);
	if (!node)
		return 0;

	usteer_telemetry_parse_metadata(MEAS_SOURCE_BEACON, msg, &metadata);
	usteer_telemetry_add(sta, node, &ln->node, MEAS_SOURCE_BEACON,
			    blobmsg_get_u16(tb[BR_RCPI]), blobmsg_get_u16(tb[BR_RSNI]), current_time, &metadata);
	return 0;
}

static int
usteer_local_node_handle_link_measurement_report(struct usteer_local_node *ln, struct blob_attr *msg)
{
	enum {
		LMR_ADDRESS,
		LMR_RCPI,
		LMR_RSNI,
		__LMR_MAX
	};
	struct blobmsg_policy policy[__LMR_MAX] = {
		[LMR_ADDRESS] = { .name = "address", .type = BLOBMSG_TYPE_STRING },
		[LMR_RCPI] = { .name = "rcpi", .type = BLOBMSG_TYPE_INT16 },
		[LMR_RSNI] = { .name = "rsni", .type = BLOBMSG_TYPE_INT16 },
	};
	struct blob_attr *tb[__LMR_MAX];
	struct usteer_report_metadata metadata;
	uint8_t *addr;
	struct sta *sta;

	if (!msg || !usteer_parse_fields(policy, __LMR_MAX, tb, blob_data(msg), blob_len(msg)))
		return 0;
	if (!tb[LMR_ADDRESS] || !tb[LMR_RCPI] || !tb[LMR_RSNI])
		return 0;

	addr = (uint8_t *) ether_aton(blobmsg_get_string(tb[LMR_ADDRESS]));
	if (!addr)
		return 0;

	sta = usteer_sta_get(addr, false);
	if (!sta)
		return 0;

	usteer_telemetry_parse_metadata(MEAS_SOURCE_LINK, msg, &metadata);
	usteer_telemetry_add(sta, &ln->node, &ln->node, MEAS_SOURCE_LINK,
			    blobmsg_get_u16(tb[LMR_RCPI]), blobmsg_get_u16(tb[LMR_RSNI]), current_time, &metadata);
	return 0;
}

static int
usteer_handle_event(struct ubus_context *ctx, struct ubus_object *obj,
		   struct ubus_request_data *req, const char *method,
		   struct blob_attr *msg)
{
	enum {
		EVENT_ADDR,
		EVENT_SIGNAL,
		EVENT_TARGET,
		EVENT_FREQ,
		__EVENT_MAX
	};
	struct blobmsg_policy policy[__EVENT_MAX] = {
		[EVENT_ADDR] = { .name = "address", .type = BLOBMSG_TYPE_STRING },
		[EVENT_SIGNAL] = { .name = "signal", .type = BLOBMSG_TYPE_INT32 },
		[EVENT_TARGET] = { .name = "target", .type = BLOBMSG_TYPE_STRING },
		[EVENT_FREQ] = { .name = "freq", .type = BLOBMSG_TYPE_INT32 },
	};
	enum usteer_event_type ev_type = __EVENT_TYPE_MAX;
	struct blob_attr *tb[__EVENT_MAX];
	struct usteer_local_node *ln;
	struct usteer_node *node;
	int signal = NO_SIGNAL;
	int freq = 0;
	const char *addr_str;
	const uint8_t *addr;
	int i;
	bool ret;

	if (!method || !msg)
		return UBUS_STATUS_INVALID_ARGUMENT;
	usteer_update_time();

	ln = container_of(obj, struct usteer_local_node, ev.obj);

	if(!strcmp(method, "bss-transition-query")) {
		return usteer_handle_bss_tm_query(ln, msg);
	} else if(!strcmp(method, "bss-transition-response")) {
		return usteer_handle_bss_tm_response(ln, msg);
	} else if(!strcmp(method, "beacon-report")) {
		return usteer_local_node_handle_beacon_report(ln, msg);
	} else if(!strcmp(method, "link-measurement-report")) {
		return usteer_local_node_handle_link_measurement_report(ln, msg);
	}

	for (i = 0; i < ARRAY_SIZE(event_types); i++) {
		if (strcmp(method, event_types[i]) != 0)
			continue;

		ev_type = i;
		break;
	}

	/* Ignore unrelated notifications; never index stats with the sentinel. */
	if ((unsigned int)ev_type >= __EVENT_TYPE_MAX)
		return 0;
	node = &ln->node;
	if (!usteer_parse_fields(policy, __EVENT_MAX, tb, blob_data(msg), blob_len(msg)))
		return UBUS_STATUS_INVALID_ARGUMENT;
	if (!tb[EVENT_ADDR] || !tb[EVENT_FREQ])
		return UBUS_STATUS_INVALID_ARGUMENT;

	if (tb[EVENT_SIGNAL])
		signal = (int32_t) blobmsg_get_u32(tb[EVENT_SIGNAL]);

	if (tb[EVENT_FREQ])
		freq = blobmsg_get_u32(tb[EVENT_FREQ]);

	addr_str = blobmsg_data(tb[EVENT_ADDR]);
	addr = (uint8_t *) ether_aton(addr_str);
	if (!addr)
		return UBUS_STATUS_INVALID_ARGUMENT;

	ret = usteer_handle_sta_event(node, addr, ev_type, freq, signal);

	MSG(DEBUG, "received %s event from %s, signal=%d, freq=%d, handled:%s\n",
	    method, addr_str, signal, freq, ret ? "true" : "false");

	return ret ? 0 : 17 /* WLAN_STATUS_AP_UNABLE_TO_HANDLE_NEW_STA */;
}

static void
usteer_local_node_assoc_update(struct sta_info *si, struct blob_attr *data)
{
	enum {
		MSG_ASSOC,
		__MSG_MAX,
	};
	static struct blobmsg_policy policy[__MSG_MAX] = {
		[MSG_ASSOC] = { "assoc", BLOBMSG_TYPE_BOOL },
	};
	struct blob_attr *tb[__MSG_MAX];
	struct usteer_remote_node *rn;
	struct sta_info *remote_si;

	if (!data || !usteer_parse_fields(policy, __MSG_MAX, tb, blobmsg_data(data), blobmsg_data_len(data)))
		return;
	if (tb[MSG_ASSOC] && blobmsg_get_u8(tb[MSG_ASSOC])) {
		if (si->connected == STA_NOT_CONNECTED) {
			/* New connection. Check if STA roamed. */
			for_each_remote_node(rn) {
				remote_si = usteer_sta_info_get(si->sta, &rn->node, NULL);
				if (!remote_si)
					continue;

				if (current_time - remote_si->last_connected < config.roam_process_timeout) {
					rn->node.roam_events.source++;
					/* Don't abort looking for roam sources here.
					 * The client might have roamed via another node
					 * within the roam-timeout.
					 */
				}
			}
		}
		if (!si->connected_since)
			si->connected_since = current_time;
		si->connected = STA_CONNECTED;
		/* Cancel a pending disconnected-entry expiration immediately. */
		usteer_sta_info_update_timeout(si, config.local_sta_timeout);
	}
}

static void
usteer_local_node_update_sta_rrm_wnm(struct sta_info *si, struct blob_attr *client_attr)
{
	enum { CAP_MBO, CAP_RRM, CAP_WNM, CAP_MAX };
	static const struct blobmsg_policy policy[CAP_MAX] = {
		[CAP_MBO] = { "mbo", BLOBMSG_TYPE_BOOL },
		[CAP_RRM] = { "rrm", BLOBMSG_TYPE_ARRAY },
		[CAP_WNM] = { "extended_capabilities", BLOBMSG_TYPE_ARRAY },
	};
	struct blob_attr *tb[CAP_MAX];
	uint8_t octet;

	si->mbo = false;
	si->rrm = 0;
	si->bss_transition = false;
	if (!client_attr || !usteer_parse_fields(policy, CAP_MAX, tb,
		blobmsg_data(client_attr), blobmsg_data_len(client_attr)))
		return;
	if (tb[CAP_MBO])
		si->mbo = !!blobmsg_get_u8(tb[CAP_MBO]);
	if (usteer_capability_octet(tb[CAP_RRM], 0, &octet))
		si->rrm = octet;
	if (usteer_capability_octet(tb[CAP_WNM], 2, &octet))
		si->bss_transition = !!(octet & (1U << 3));
}

static void
usteer_local_node_set_assoc(struct usteer_local_node *ln, struct blob_attr *cl
#ifdef USTEER_OBSERVER_LAB
	, uint64_t request_ticket, bool fixture_direct
#endif
)
{
	struct usteer_node *node = &ln->node;
	struct usteer_node_handler *h;
	struct blob_attr *cur;
	struct sta_info *si;
	struct sta *sta;
	int n_assoc = 0;
	int rem;

	/* A malformed nested assoc field must not turn a valid station into
	 * an observed disconnect. Validate the entire snapshot before mutation. */
	static const struct blobmsg_policy assoc_policy = { "assoc", BLOBMSG_TYPE_BOOL };
	struct blob_attr *assoc;
#ifdef USTEER_OBSERVER_LAB
	uint64_t coverage_ticket = obs_coverage_begin(&observer_coverage,
		node->disabled ? 0 : node->telemetry_context);
	uint64_t associated_ids[OBS_COVERAGE_MAX];
	unsigned int associated_count = 0, settled_count = 0;
	bool settled_matches = true;
	if (!coverage_ticket)
		obs_daemon_gap();
	uint64_t continuity = obs_daemon_gap_token();
#endif
	blobmsg_for_each_attr(cur, cl, rem) {
		if (!blobmsg_check_attr_len(cur, true, rem) ||
		    blobmsg_type(cur) != BLOBMSG_TYPE_TABLE ||
		    !ether_aton(blobmsg_name(cur)) ||
		    !usteer_parse_fields(&assoc_policy, 1, &assoc,
			blobmsg_data(cur), blobmsg_data_len(cur)) ||
		    !assoc || blobmsg_get_u8(assoc) > 1) {
#ifdef USTEER_OBSERVER_LAB
			obs_coverage_end(&observer_coverage, coverage_ticket, 0, false, 0);
			obs_daemon_gap();
#endif
			return;
		}
#ifdef USTEER_OBSERVER_LAB
		/* The original validated row, not the successfully allocated subset. */
		if (coverage_ticket && !observer_coverage.tainted)
			obs_coverage_row(&observer_coverage, coverage_ticket,
				(const uint8_t *)ether_aton(blobmsg_name(cur)), blobmsg_get_u8(assoc));
#endif
	}
	if (rem) {
#ifdef USTEER_OBSERVER_LAB
		obs_coverage_end(&observer_coverage, coverage_ticket, 0, false, 0);
			obs_daemon_gap();
#endif
		return;
	}
	usteer_update_time();

	list_for_each_entry(si, &node->sta_info, node_list) {
		if (si->connected)
			si->connected = STA_DISCONNECTED;
	}

	blobmsg_for_each_attr(cur, cl, rem) {
		uint8_t *addr = (uint8_t *) ether_aton(blobmsg_name(cur));
		bool create;

		if (!addr)
			continue;

		if (blobmsg_type(cur) != BLOBMSG_TYPE_TABLE)
			continue;
		sta = usteer_sta_get(addr, true);
		if (!sta)
			continue;
		si = usteer_sta_info_get(sta, node, &create);
		if (!si)
			continue;
		list_for_each_entry(h, &node_handlers, list) {
			if (!h->update_sta)
				continue;

			h->update_sta(node, si);
		}
		usteer_local_node_assoc_update(si, cur);
		if (si->connected == STA_CONNECTED) {
			si->last_connected = current_time;
			n_assoc++;
		}

		/* Read RRM information */
		usteer_local_node_update_sta_rrm_wnm(si, cur);
#ifdef USTEER_OBSERVER_LAB
		/* Missing allocations never reach this accounting point. */
		if (coverage_ticket)
			obs_coverage_processed(&observer_coverage, coverage_ticket,
				si->sta->addr, si->connected == STA_CONNECTED);
		if (coverage_ticket && obs_daemon_ready() && si->connected == STA_CONNECTED) {
			if (!si->observer_id || associated_count == OBS_COVERAGE_MAX)
				obs_coverage_reject(&observer_coverage);
			else
				associated_ids[associated_count++] = si->observer_id;
		}
#endif
	}

	node->n_assoc = n_assoc;

	list_for_each_entry(si, &node->sta_info, node_list) {
#ifdef USTEER_OBSERVER_LAB
		/* This existing final pass sees rows after all update handlers.
		 * n_assoc alone cannot prove a previously processed row is
		 * still associated. Do bounded set accounting, never alter it. */
		if (coverage_ticket && continuity && settled_matches &&
		    si->connected == STA_CONNECTED) {
			bool found = false;
			for (unsigned int i = 0; i < associated_count; ++i)
				if (associated_ids[i] == si->observer_id) {
					found = true;
					break;
				}
			if (!found || settled_count == OBS_COVERAGE_MAX)
				settled_matches = false;
			else
				settled_count++;
		}
#endif
		if (si->connected != STA_DISCONNECTED)
			continue;

		usteer_sta_disconnected(si);
		MSG(VERBOSE, "station "MAC_ADDR_FMT" disconnected from node %s\n",
			MAC_ADDR_DATA(si->sta->addr), usteer_node_name(node));
	}
#ifdef USTEER_OBSERVER_LAB
	if (continuity && (continuity != obs_daemon_gap_token() ||
	    !settled_matches || settled_count != associated_count))
		obs_coverage_reject(&observer_coverage);
	obs_coverage_end(&observer_coverage, coverage_ticket, node->telemetry_context,
		!node->disabled && n_assoc >= 0, n_assoc >= 0 ? (unsigned int)n_assoc : 0);
	if (coverage_ticket && observer_coverage.result == OBS_COV_ROWS_OK &&
	    associated_count == (unsigned int)n_assoc) {
#ifdef USTEER_OBSERVER_FIXTURE_DIRECT
		if (fixture_direct) {
			(void)obs_daemon_settled(node->observer_id, associated_ids, associated_count);
			return;
		}
#else
		(void)fixture_direct;
#endif
		if (obs_req_stage_rows(&observer_requests, observer_binding(ln), request_ticket,
		    obs_daemon_revision(), associated_ids, associated_count))
			return;
	}
	obs_daemon_gap();
#endif
}

static void
usteer_local_node_list_cb(struct ubus_request *req, int type, struct blob_attr *msg)
{
	enum {
		MSG_FREQ,
		MSG_CLIENTS,
		__MSG_MAX,
	};
	static struct blobmsg_policy policy[__MSG_MAX] = {
		[MSG_FREQ] = { "freq", BLOBMSG_TYPE_INT32 },
		[MSG_CLIENTS] = { "clients", BLOBMSG_TYPE_TABLE },
	};
	struct blob_attr *tb[__MSG_MAX];
	struct usteer_local_node *ln;
	struct usteer_node *node;

	ln = container_of(req, struct usteer_local_node, req);
	node = &ln->node;
#ifdef USTEER_OBSERVER_LAB
	uint64_t request_ticket = 0;
	if (obs_daemon_ready()) {
		if (ln->req_state == REQ_CLIENTS)
			request_ticket = obs_req_data(&observer_requests, observer_binding(ln), observer_now());
		if (!request_ticket)
			obs_daemon_gap();
	}
#endif

	if (!msg || !usteer_parse_fields(policy, __MSG_MAX, tb, blob_data(msg), blob_len(msg))) {
#ifdef USTEER_OBSERVER_LAB
		obs_coverage_reject(&observer_coverage);
		obs_daemon_gap();
#endif
		return;
	}
	if (!tb[MSG_FREQ] || !tb[MSG_CLIENTS]) {
#ifdef USTEER_OBSERVER_LAB
		obs_coverage_reject(&observer_coverage);
		obs_daemon_gap();
#endif
		return;
	}

	if (node->freq != (int)blobmsg_get_u32(tb[MSG_FREQ]))
		usteer_telemetry_context_changed(node);
	node->freq = blobmsg_get_u32(tb[MSG_FREQ]);
	usteer_local_node_set_assoc(ln, tb[MSG_CLIENTS]
#ifdef USTEER_OBSERVER_LAB
		, request_ticket, false
#endif
	);
}

static void
usteer_node_run_update_script(struct usteer_node *node)
{
	struct usteer_local_node *ln = container_of(node, struct usteer_local_node, node);
	char *val;

	if (!node_up_script)
		return;

	val = alloca(strlen(node_up_script) + strlen(ln->iface) + 8);
	sprintf(val, "%s '%s'", node_up_script, ln->iface);
	if (system(val))
		MSG(INFO, "failed to execute %s\n", val);
}

static void
usteer_check_node_enabled(struct usteer_local_node *ln)
{
	bool ssid_disabled = config.ssid_list;
	struct blob_attr *cur;
	int rem;

	if (config.ssid_list && !ln->node.ssid[0])
		ssid_disabled = false;

	blobmsg_for_each_attr(cur, config.ssid_list, rem) {
		if (strcmp(blobmsg_get_string(cur), ln->node.ssid) != 0)
			continue;

		ssid_disabled = false;
		break;
	}

	if (ln->node.disabled == ssid_disabled)
		return;

	ln->node.disabled = ssid_disabled;
#ifdef USTEER_OBSERVER_LAB
	if (!observer_discovery.active)
		observer_discovery_lost();
#endif
	/* A new SSID membership may invalidate pending telemetry context. */
	usteer_telemetry_context_changed(&ln->node);

	if (ssid_disabled) {
		MSG(INFO, "Disconnecting from local node %s\n", usteer_node_name(&ln->node));
		usteer_local_node_state_reset(ln);
		uloop_timeout_cancel(&ln->bss_tm_queries_timeout);
		usteer_local_node_pending_bss_tm_free(ln);
		usteer_sta_node_cleanup(&ln->node);
		usteer_measurement_report_node_cleanup(&ln->node);
		uloop_timeout_cancel(&ln->update);
#ifdef USTEER_OBSERVER_LAB
		ln->observer_subscribed = false;
#endif
		ubus_unsubscribe(ubus_ctx, &ln->ev, ln->obj_id);
		return;
	}

	MSG(INFO, "Connecting to local node %s\n", usteer_node_name(&ln->node));
#ifdef USTEER_OBSERVER_LAB
	ln->observer_subscribed = !ubus_subscribe(ubus_ctx, &ln->ev, ln->obj_id);
	if (!ln->observer_subscribed)
		observer_discovery_lost();
#else
	ubus_subscribe(ubus_ctx, &ln->ev, ln->obj_id);
#endif
	uloop_timeout_set(&ln->update, 1);
	usteer_node_run_update_script(&ln->node);
}

static void
usteer_local_node_status_cb(struct ubus_request *req, int type, struct blob_attr *msg)
{
	enum {
		MSG_SSID,
		MSG_FREQ,
		MSG_CHANNEL,
		MSG_OP_CLASS,
		MSG_BEACON_INTERVAL,
		__MSG_MAX,
	};
	static struct blobmsg_policy policy[__MSG_MAX] = {
		[MSG_SSID] = { "ssid", BLOBMSG_TYPE_STRING },
		[MSG_FREQ] = { "freq", BLOBMSG_TYPE_INT32 },
		[MSG_CHANNEL] = { "channel", BLOBMSG_TYPE_INT32 },
		[MSG_OP_CLASS] = { "op_class", BLOBMSG_TYPE_INT32 },
		[MSG_BEACON_INTERVAL] = { "beacon_interval", BLOBMSG_TYPE_INT32 },
	};
	struct blob_attr *tb[__MSG_MAX];
	struct usteer_local_node *ln;
	struct usteer_node *node;

	ln = container_of(req, struct usteer_local_node, req);
	node = &ln->node;

	if (!msg || !usteer_parse_fields(policy, __MSG_MAX, tb, blob_data(msg), blob_len(msg)))
		return;
	if ((tb[MSG_FREQ] && node->freq != (int)blobmsg_get_u32(tb[MSG_FREQ])) ||
	    (tb[MSG_CHANNEL] && node->channel != (int)blobmsg_get_u32(tb[MSG_CHANNEL])) ||
	    (tb[MSG_OP_CLASS] && node->op_class != (int)blobmsg_get_u32(tb[MSG_OP_CLASS])))
		usteer_telemetry_context_changed(node);
	if (tb[MSG_SSID]) {
		const char *ssid = blobmsg_get_string(tb[MSG_SSID]);

		if (strcmp(node->ssid, ssid) != 0) {
			usteer_telemetry_context_changed(node);
			snprintf(node->ssid, sizeof(node->ssid), "%s", ssid);
			usteer_check_node_enabled(ln);
		}
	}
	if (tb[MSG_FREQ])
		node->freq = blobmsg_get_u32(tb[MSG_FREQ]);
	if (tb[MSG_CHANNEL])
		node->channel = blobmsg_get_u32(tb[MSG_CHANNEL]);
	if (tb[MSG_OP_CLASS])
		node->op_class = blobmsg_get_u32(tb[MSG_OP_CLASS]);	

	/* Local-Node */
	if (tb[MSG_BEACON_INTERVAL])
		ln->beacon_interval = blobmsg_get_u32(tb[MSG_BEACON_INTERVAL]);
}

static void
usteer_local_node_rrm_nr_cb(struct ubus_request *req, int type, struct blob_attr *msg)
{
	static const struct blobmsg_policy policy = {
		"value", BLOBMSG_TYPE_ARRAY
	};
	struct usteer_local_node *ln;
	struct blob_attr *tb;

	ln = container_of(req, struct usteer_local_node, req);

	if (!msg || !usteer_parse_fields(&policy, 1, &tb, blob_data(msg), blob_len(msg)))
		return;
	if (!tb)
		return;

	/* A failed refresh must not advertise the old Neighbor Report as new. */
	if (!usteer_node_set_blob(&ln->node.rrm_nr, tb)) {
		usteer_node_set_blob(&ln->node.rrm_nr, NULL);
		MSG(DEBUG, "Cannot refresh local neighbor report: allocation failed\n");
	}
}

static void
usteer_local_node_req_cb(struct ubus_request *req, int ret)
{
	struct usteer_local_node *ln;

	ln = container_of(req, struct usteer_local_node, req);
#ifdef USTEER_OBSERVER_LAB
	if (ln->req_state == REQ_CLIENTS && obs_daemon_ready()) {
		struct obs_req_stage stage;
		uint64_t completed_ms = observer_now();
		if (obs_req_take(&observer_requests, observer_binding(ln), completed_ms,
		    obs_daemon_revision(), ret == 0, &stage)) {
			if (obs_daemon_settled(stage.binding.ap, stage.ids, stage.count))
				observer_record_completed(ln, &stage, completed_ms);
		} else {
			obs_daemon_gap();
		}
	} else if (obs_req_cancel(&observer_requests, ln->node.observer_id)) {
		obs_daemon_gap();
	}
#endif
	uloop_timeout_set(&ln->req_timer, 1);
}

static bool
usteer_add_rrm_data(struct usteer_local_node *ln, struct usteer_node *node)
{
	if (node == &ln->node)
		return false;

	if (!node->rrm_nr)
		return false;

	/* Remote node only adds same SSID. Required for local-node. */
	if (strcmp(ln->node.ssid, node->ssid) != 0)
		return false;

	blobmsg_add_field(&b, BLOBMSG_TYPE_ARRAY, "",
			  blobmsg_data(node->rrm_nr),
			  blobmsg_data_len(node->rrm_nr));

	return true;
}

static void
usteer_local_node_prepare_rrm_set(struct usteer_local_node *ln)
{
	struct usteer_node *node, *last_remote_neighbor = NULL;
	int i = 0;
	void *c;

	c = blobmsg_open_array(&b, "list");
	for_each_local_node(node) {
		if (i >= config.max_neighbor_reports)
			break;
		if (usteer_add_rrm_data(ln, node))
			i++;
	}

	while (i < config.max_neighbor_reports) {
		node = usteer_node_get_next_neighbor(&ln->node, last_remote_neighbor);
		if (!node) {
			/* No more nodes available */
			break;
		}

		last_remote_neighbor = node;
		if (usteer_add_rrm_data(ln, node))
			i++;
	}
		
	blobmsg_close_array(&b, c);
}

static void
usteer_local_node_state_next(struct uloop_timeout *timeout)
{
	struct usteer_local_node *ln;
	int ret;

	ln = container_of(timeout, struct usteer_local_node, req_timer);
	if (ln->node.disabled)
		return;

	ln->req_state++;
	if (ln->req_state >= __REQ_MAX) {
		ln->req_state = REQ_IDLE;
		return;
	}

	blob_buf_init(&b, 0);
	switch (ln->req_state) {
	case REQ_CLIENTS:
#ifdef USTEER_OBSERVER_LAB
		;
		uint64_t issued_ms = obs_daemon_ready() ? observer_now() : 0;
		obs_completed_drop(&observer_completed, ln->node.observer_id);
		obs_daemon_capture_pending(ln->node.observer_id);
#endif
		ret = ubus_invoke_async(ubus_ctx, ln->obj_id, "get_clients", b.head, &ln->req);
		ln->req.data_cb = usteer_local_node_list_cb;
#ifdef USTEER_OBSERVER_LAB
		if (obs_daemon_ready() && (ret ||
		    !obs_req_open(&observer_requests, observer_binding(ln), issued_ms)))
			obs_daemon_gap();
#endif
		break;
	case REQ_STATUS:
		ret = ubus_invoke_async(ubus_ctx, ln->obj_id, "get_status", b.head, &ln->req);
		ln->req.data_cb = usteer_local_node_status_cb;
		break;
	case REQ_RRM_SET_LIST:
		usteer_local_node_prepare_rrm_set(ln);
		ret = ubus_invoke_async(ubus_ctx, ln->obj_id, "rrm_nr_set", b.head, &ln->req);
		ln->req.data_cb = NULL;
		break;
	case REQ_RRM_GET_OWN:
		ret = ubus_invoke_async(ubus_ctx, ln->obj_id, "rrm_nr_get_own", b.head, &ln->req);
		ln->req.data_cb = usteer_local_node_rrm_nr_cb;
		break;
	default:
		return;
	}
	if (ret) {
		ln->req_state = REQ_IDLE;
		return;
	}
	ln->req.complete_cb = usteer_local_node_req_cb;
	ubus_complete_request_async(ubus_ctx, &ln->req);
}

static void
usteer_local_node_request_link_measurement(struct usteer_local_node *ln)
{
	unsigned int min_count = DIV_ROUND_UP(config.link_measurement_interval, config.local_sta_update);
	struct usteer_node *node;
	struct sta_info *si;

	node = &ln->node;

	if (ln->link_measurement_tries < min_count) {
		ln->link_measurement_tries++;
		return;
	}
	
	ln->link_measurement_tries = 0;

	if (!config.link_measurement_interval)
		return;

	list_for_each_entry(si, &node->sta_info, node_list) {
		if (si->connected != STA_CONNECTED)
			continue;

		usteer_ubus_trigger_link_measurement(si);
	}
}

static void
usteer_local_node_update(struct uloop_timeout *timeout)
{
	struct usteer_local_node *ln;
	struct usteer_node_handler *h;
	struct usteer_node *node;

	ln = container_of(timeout, struct usteer_local_node, update);
	node = &ln->node;
	usteer_update_time();

	list_for_each_entry(h, &node_handlers, list) {
		if (!h->update_node)
			continue;

		h->update_node(node);
	}

	usteer_local_node_state_reset(ln);
	uloop_timeout_set(&ln->req_timer, 1);
	usteer_local_node_kick(ln);
	usteer_band_steering_perform_steer(ln);
	usteer_local_node_request_link_measurement(ln);

	uloop_timeout_set(timeout, config.local_sta_update);
}

static void
usteer_local_node_process_bss_tm_queries(struct uloop_timeout *timeout)
{
	struct usteer_bss_tm_query *query, *tmp;
	struct usteer_local_node *ln;
	struct usteer_node *node;
	struct sta_info *si;
	struct sta *sta;
	uint8_t validity_period;

	ln = container_of(timeout, struct usteer_local_node, bss_tm_queries_timeout);
	node = &ln->node;

	validity_period = usteer_btm_validity(usteer_local_node_get_beacon_interval(ln));

	list_for_each_entry_safe(query, tmp, &ln->bss_tm_queries, list) {
		/* Also check at dispatch: config may change after enqueue or
		 * during a preceding synchronous RPC. */
		if (config.suppress_btm_query_replies)
			break;
		if (query->config_generation != btm_config_generation)
			continue;
		sta = usteer_sta_get(query->sta_addr, false);
		if (!sta)
			continue;

		si = usteer_sta_info_get(sta, node, false);
		if (!si)
			continue;

		usteer_ubus_bss_transition_request(si, query->dialog_token, false, 0, true, validity_period, NULL);
	}

	/* Free pending queries we can not handle */
	usteer_local_node_pending_bss_tm_free(ln);
}

static struct usteer_local_node *
usteer_get_node(struct ubus_context *ctx, const char *name)
{
	struct usteer_local_node *ln;
	struct usteer_node *node;
	char *str;

	ln = avl_find_element(&local_nodes, name, ln, node.avl);
	if (ln)
		return ln;

	ln = calloc_a(sizeof(*ln), &str, strlen(name) + 1);
	if (!ln) {
#ifdef USTEER_OBSERVER_LAB
		obs_daemon_fault(); /* AP topology coverage unknown. */
#endif
		return NULL;
	}
	node = &ln->node;
	node->type = NODE_TYPE_LOCAL;
	node->created = current_time;
	node->avl.key = strcpy(str, name);
	ln->ev.remove_cb = usteer_handle_remove;
	ln->ev.cb = usteer_handle_event;
	ln->update.cb = usteer_local_node_update;
	ln->req_timer.cb = usteer_local_node_state_next;
#ifdef USTEER_OBSERVER_LAB
	if (!observer_discovery.active)
		observer_discovery_lost();
	if (ubus_register_subscriber(ctx, &ln->ev))
		observer_discovery_lost();
#else
	ubus_register_subscriber(ctx, &ln->ev);
#endif
	avl_insert(&local_nodes, &node->avl);
	kvlist_init(&ln->node_info, kvlist_blob_len);
	INIT_LIST_HEAD(&node->sta_info);
	INIT_LIST_HEAD(&node->measurements);

	ln->bss_tm_queries_timeout.cb = usteer_local_node_process_bss_tm_queries;
	INIT_LIST_HEAD(&ln->bss_tm_queries);
#ifdef USTEER_OBSERVER_LAB
	obs_daemon_create(OBS_LIFE_AP, &node->observer_id);
#endif
	return ln;
}

static void
usteer_register_node(struct ubus_context *ctx, const char *name, uint32_t id)
{
	struct usteer_local_node *ln;
	struct usteer_node_handler *h;
	const char *iface;
	int offset = sizeof("hostapd.") - 1;

	iface = name + offset;
	if (strncmp(name, "hostapd.", iface - name) != 0)
		return;

	MSG(INFO, "Creating local node %s\n", name);
	ln = usteer_get_node(ctx, name);
	if (!ln)
		return;
#ifdef USTEER_OBSERVER_LAB
	/* A reused local object for a different hostapd object is not proof
	 * of the same AP lifetime. Refuse this session until a new producer. */
	if (ln->obj_id && ln->obj_id != id) {
		observer_discovery_lost();
		obs_daemon_fault();
	}
#endif
	if (ln->obj_id != id)
		usteer_telemetry_context_changed(&ln->node);
	ln->obj_id = id;
#ifdef USTEER_OBSERVER_LAB
	/* Bind scalar identities before any reentrant RPC. The lookup DATA
	 * path and object pointer are not retained across those calls. */
	if (observer_discovery.active && !observer_discovery.bad &&
	    !obs_discovery_bind(&observer_discovery, id, ln->node.observer_id))
		obs_daemon_discovery_lost();
#endif
	ln->iface = usteer_node_name(&ln->node) + offset;
	ln->ifindex = if_nametoindex(ln->iface);

	blob_buf_init(&b, 0);
	blobmsg_add_u32(&b, "notify_response", 1);
	ubus_invoke(ctx, id, "notify_response", b.head, NULL, NULL, 1000);

	blob_buf_init(&b, 0);
	blobmsg_add_u8(&b, "neighbor_report", 1);
	blobmsg_add_u8(&b, "link_measurement", 1);
	blobmsg_add_u8(&b, "beacon_report", 1);
	blobmsg_add_u8(&b, "bss_transition", 1);
	ubus_invoke(ctx, id, "bss_mgmt_enable", b.head, NULL, NULL, 1000);

	list_for_each_entry(h, &node_handlers, list) {
		if (!h->init_node)
			continue;

		h->init_node(&ln->node);
	}

	ln->node.disabled = true;
	usteer_check_node_enabled(ln);
}

static void
usteer_event_handler(struct ubus_context *ctx, struct ubus_event_handler *ev,
		    const char *type, struct blob_attr *msg)
{
	static const struct blobmsg_policy policy[2] = {
		{ .name = "id", .type = BLOBMSG_TYPE_INT32 },
		{ .name = "path", .type = BLOBMSG_TYPE_STRING },
	};
	struct blob_attr *tb[2];
	const char *path;
#ifdef USTEER_OBSERVER_LAB
	/* Discovery cannot be renewed from event delivery; even an event
	 * during lookup may represent an ambiguous enumeration window. */
	if (observer_discovery.session)
		observer_discovery_lost();
#endif

	if (!msg || !usteer_parse_fields(policy, 2, tb, blob_data(msg), blob_len(msg)))
		return;

	if (!tb[0] || !tb[1])
		return;

	path = blobmsg_data(tb[1]);
	usteer_register_node(ctx, path, blobmsg_get_u32(tb[0]));
}

static int
usteer_register_events(struct ubus_context *ctx)
{
	static struct ubus_event_handler handler = {
	    .cb = usteer_event_handler
	};

	return ubus_register_event_handler(ctx, &handler, "ubus.object.add");
}

static void
node_list_cb(struct ubus_context *ctx, struct ubus_object_data *obj, void *priv)
{
#ifdef USTEER_OBSERVER_LAB
	if (observer_discovery.active &&
	    strncmp(obj->path, "hostapd.", sizeof("hostapd.") - 1) == 0) {
		if (!obs_discovery_note(&observer_discovery, obj->id))
			obs_daemon_discovery_lost();
	} else if (observer_discovery.active)
		observer_discovery_lost();
#endif
	usteer_register_node(ctx, obj->path, obj->id);
}

int
usteer_local_node_get_beacon_interval(struct usteer_local_node *ln)
{
	/* Check if beacon-interval is not available (pre-21.02+) */
	if (ln->beacon_interval < 1)
		return 100;

	return ln->beacon_interval;
}

void config_commit_node_up_script(char *script)
{
	struct usteer_node *node;

	if ((!script && !node_up_script) ||
	    (script && node_up_script && !strcmp(script, node_up_script))) {
		free(script);
		return;
	}
	free(node_up_script);
	node_up_script = script;
	if (!node_up_script)
		return;
	for_each_local_node(node)
		usteer_node_run_update_script(node);
}

void config_set_node_up_script(struct blob_attr *data)
{
	const char *val;
	char *copy = NULL;

	if (!data)
		return;
	val = blobmsg_get_string(data);
	if (*val) {
		copy = strdup(val);
		if (!copy)
			return;
	}
	config_commit_node_up_script(copy);
}

void config_get_node_up_script(struct blob_buf *buf)
{
	if (!node_up_script)
		return;

	blobmsg_add_string(buf, "node_up_script", node_up_script);
}

void config_commit_ssid_list(struct blob_attr *value)
{
	struct usteer_local_node *ln;

	free(config.ssid_list);
	config.ssid_list = value;
	avl_for_each_element(&local_nodes, ln, node.avl)
		usteer_check_node_enabled(ln);
}

void config_set_ssid_list(struct blob_attr *data)
{
	struct blob_attr *copy = NULL;

	if (data && blobmsg_len(data)) {
		copy = blob_memdup(data);
		if (!copy)
			return;
	}
	config_commit_ssid_list(copy);
}

void config_get_ssid_list(struct blob_buf *buf)
{
	if (config.ssid_list)
		blobmsg_add_blob(buf, config.ssid_list);
}

void config_commit_aggressiveness_mac_list(struct blob_attr *value)
{
	free(config.aggressiveness_mac_list);
	config.aggressiveness_mac_list = value;
}

void config_set_aggressiveness_mac_list(struct blob_attr *data)
{
	struct blob_attr *copy = NULL;

	if (data && blobmsg_len(data)) {
		copy = blob_memdup(data);
		if (!copy)
			return;
	}
	config_commit_aggressiveness_mac_list(copy);
}

void config_get_aggressiveness_mac_list(struct blob_buf *buf)
{
	if (config.aggressiveness_mac_list)
		blobmsg_add_blob(buf, config.aggressiveness_mac_list);
}

void usteer_local_nodes_init(struct ubus_context *ctx)
{
#ifdef USTEER_OBSERVER_LAB
	int events_ret = usteer_register_events(ctx);
	if (obs_daemon_ready() &&
	    !obs_discovery_begin(&observer_discovery, obs_daemon_session(),
		usteer_policy_config_generation, observer_now(), events_ret == 0))
		obs_daemon_discovery_lost();
	int lookup_ret = ubus_lookup(ctx, "hostapd.*", node_list_cb, NULL);
	if (observer_discovery.active) {
		unsigned int matched = 0;
		struct usteer_node *node;
		/* Bounded validation only: membership must agree with the actual
		 * tracked objects, including disabled nodes. No additional RPC. */
		avl_for_each_element(&local_nodes,node,avl) {
			struct usteer_local_node *ln = container_of(node, struct usteer_local_node, node);
			bool found = false;
			for (unsigned int i = 0; i < observer_discovery.count; ++i)
				if (observer_discovery.members[i].ap == node->observer_id &&
				    observer_discovery.members[i].peer == ln->obj_id)
					found = true;
			if (!found || matched == OBS_LIFE_AP_MAX) {
				observer_discovery_lost();
				break;
			}
			matched++;
		}
		if (!obs_discovery_finish(&observer_discovery, obs_daemon_session(),
			usteer_policy_config_generation, observer_now(), lookup_ret == 0, matched))
			obs_daemon_discovery_lost();
	}
	observer_scope_bind();
#else
	usteer_register_events(ctx);
	ubus_lookup(ctx, "hostapd.*", node_list_cb, NULL);
#endif
}
