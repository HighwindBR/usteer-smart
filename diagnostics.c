/* SPDX-License-Identifier: GPL-2.0-only */
#include "usteer.h"
#include "node.h"
#include "steering_safety.h"
#include <stdio.h>
#include <string.h>

static const char *const reasons[DIAG_REASON_MAX] = {
	[DIAG_NOT_EVALUATED] = "not_evaluated", [DIAG_ELIGIBLE] = "eligible",
	[DIAG_NOT_CONNECTED] = "not_connected", [DIAG_NODE_DISABLED] = "node_disabled",
	[DIAG_UNKNOWN_SIGNAL] = "unknown_signal", [DIAG_AGGRESSION_DISABLED] = "aggressiveness_disabled",
	[DIAG_PENDING_KICK] = "pending_kick", [DIAG_VALIDITY] = "request_validity",
	[DIAG_RESPONSE_COOLDOWN] = "response_cooldown", [DIAG_KICK_COOLDOWN] = "kick_cooldown",
	[DIAG_CONNECTION_AGE] = "connection_age", [DIAG_NO_5GHZ_EVIDENCE] = "no_5ghz_evidence",
	[DIAG_BELOW_THRESHOLD] = "below_threshold", [DIAG_NO_BTM_SUPPORT] = "no_btm_support",
	[DIAG_NO_TARGET] = "no_target", [DIAG_SIGNAL_ABOVE_TRIGGER] = "signal_above_trigger",
	[DIAG_RPC_OK] = "rpc_ok", [DIAG_RPC_FAILED] = "rpc_failed",
};
static const char *const events[DIAG_EVENT_MAX] = {
	[DIAG_BAND_REQUEST] = "band_request", [DIAG_ROAM_REQUEST] = "roam_request",
	[DIAG_QUERY_REPLY] = "query_reply", [DIAG_RESPONSE] = "response",
	[DIAG_NO_CANDIDATE] = "no_candidate",
};
struct diag_entry {
	uint64_t seq, time;
	uint8_t mac[6];
	char node[64];
	int signal, status;
	enum usteer_diag_event event;
};
static struct diag_entry history[USTEER_DIAG_CAPACITY];
static uint64_t seq, request_ok, request_failed, responses_ok, responses_rejected, no_candidate;
static uint64_t band_requests, roam_requests, query_replies;
static unsigned int head, count;

static const char *reason_name(enum usteer_diag_reason reason)
{
	return (unsigned int)reason < DIAG_REASON_MAX && reasons[reason] ? reasons[reason] : "unknown";
}
void usteer_diag_record(struct sta_info *si, enum usteer_diag_event event, int status)
{
	struct diag_entry *e;
	if ((unsigned int)event >= DIAG_EVENT_MAX)
		return;
	e = &history[head];
	e->seq = ++seq;
	e->time = current_time;
	e->event = event;
	e->status = status;
	e->signal = si->signal;
	memcpy(e->mac, si->sta->addr, sizeof(e->mac));
	snprintf(e->node, sizeof(e->node), "%s", usteer_node_name(si->node));
	head = (head + 1) % USTEER_DIAG_CAPACITY;
	if (count < USTEER_DIAG_CAPACITY)
		count++;
	switch (event) {
	case DIAG_RESPONSE:
		if (status) responses_rejected++; else responses_ok++;
		return;
	case DIAG_NO_CANDIDATE:
		no_candidate++;
		return;
	case DIAG_BAND_REQUEST: band_requests++; break;
	case DIAG_ROAM_REQUEST: roam_requests++; break;
	case DIAG_QUERY_REPLY: query_replies++; break;
	default: return;
	}
	if (status) request_failed++; else request_ok++;
}
void usteer_diag_dump(struct blob_buf *b)
{
	struct usteer_node *node;
	struct sta_info *si;
	void *a, *t;
	unsigned int i;
	blobmsg_add_string(b, "version", USTEER_DIAG_VERSION);
	blobmsg_add_u32(b, "schema_version", 1);
	blobmsg_add_u64(b, "monotonic_ms", current_time);
	blobmsg_add_u32(b, "history_capacity", USTEER_DIAG_CAPACITY);
	blobmsg_add_u64(b, "history_overwritten", seq - count);
	blobmsg_add_string(b, "response_correlation", "uncorrelated");
	t = blobmsg_open_table(b, "counters");
	blobmsg_add_u64(b, "band_requests", band_requests);
	blobmsg_add_u64(b, "roam_requests", roam_requests);
	blobmsg_add_u64(b, "query_replies", query_replies);
	blobmsg_add_u64(b, "rpc_ok", request_ok);
	blobmsg_add_u64(b, "rpc_failed", request_failed);
	blobmsg_add_u64(b, "responses_accepted", responses_ok);
	blobmsg_add_u64(b, "responses_rejected", responses_rejected);
	blobmsg_add_u64(b, "no_candidate", no_candidate);
	blobmsg_close_table(b, t);
	a = blobmsg_open_array(b, "history");
	for (i = 0; i < count; i++) {
		const struct diag_entry *e = &history[(head + USTEER_DIAG_CAPACITY - count + i) % USTEER_DIAG_CAPACITY];
		t = blobmsg_open_table(b, NULL);
		blobmsg_add_u64(b, "seq", e->seq);
		blobmsg_add_u64(b, "monotonic_ms", e->time);
		blobmsg_add_string(b, "event", events[e->event]);
		blobmsg_printf(b, "mac", MAC_ADDR_FMT, MAC_ADDR_DATA(e->mac));
		blobmsg_add_string(b, "node", e->node);
		blobmsg_add_u32(b, "signal", e->signal);
		blobmsg_add_u32(b, "status", e->status);
		blobmsg_close_table(b, t);
	}
	blobmsg_close_array(b, a);
	a = blobmsg_open_array(b, "clients");
	for_each_local_node(node) {
		list_for_each_entry(si, &node->sta_info, node_list) {
			uint64_t remaining = 0;
			enum usteer_diag_reason eligibility;
			if (si->connected != STA_CONNECTED)
				continue;
			eligibility = usteer_policy_roam_reason(si, &remaining);
			t = blobmsg_open_table(b, NULL);
			blobmsg_printf(b, "mac", MAC_ADDR_FMT, MAC_ADDR_DATA(si->sta->addr));
			blobmsg_add_string(b, "node", usteer_node_name(node));
			blobmsg_add_string(b, "eligibility", reason_name(eligibility));
			blobmsg_add_u64(b, "remaining_ms", remaining);
			blobmsg_add_string(b, "last_band_decision", reason_name(si->diag_band));
			blobmsg_add_u64(b, "last_band_ms", si->diag_band_time);
			blobmsg_add_string(b, "last_roam_decision", reason_name(si->diag_roam));
			blobmsg_add_u64(b, "last_roam_ms", si->diag_roam_time);
			blobmsg_close_table(b, t);
		}
	}
	blobmsg_close_array(b, a);
}
