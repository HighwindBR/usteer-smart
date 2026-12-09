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

#include "usteer.h"
#include "node.h"
#include "event.h"
#include "steering_safety.h"

static bool
below_assoc_threshold(struct usteer_node *node_cur, struct usteer_node *node_new)
{
	int64_t n_assoc_cur = node_cur->n_assoc;
	int64_t n_assoc_new = node_new->n_assoc;
	bool ref_5g = node_cur->freq > 4000;
	bool node_5g = node_new->freq > 4000;

	if (!config.load_balancing_threshold)
		return false;

	if (ref_5g && !node_5g)
		n_assoc_new += config.band_steering_threshold;
	else if (!ref_5g && node_5g)
		n_assoc_cur += config.band_steering_threshold;

	n_assoc_new += config.load_balancing_threshold;

	return n_assoc_new <= n_assoc_cur;
}

static uint32_t
better_signal_strength(struct sta_info *si_cur, struct sta_info *si_new)
{
	struct usteer_node *node_cur = si_cur->node;
	struct usteer_node *node_new = si_new->node;
	int signal_cur = si_cur->signal;
	int signal_new = si_new->signal;
	bool cur_2ghz = node_cur->freq >= 2400 && node_cur->freq < 4000;
	bool new_2ghz = node_new->freq >= 2400 && node_new->freq < 4000;

	/* Preserve RC1/RC2 integer safety and fail closed on absent samples. */
	if (signal_cur == NO_SIGNAL || signal_new == NO_SIGNAL)
		return 0;

	/* Upstream preference: choose viable 5 GHz over 2.4 GHz and avoid
	 * steering a healthy 5 GHz client backwards based on RSSI alone. */
	if (node_cur->freq >= 2400 && node_new->freq >= 2400 &&
	    cur_2ghz != new_2ghz) {
		if (!new_2ghz &&
		    signal_new >= usteer_snr_to_signal(node_new, config.band_steering_min_snr))
			return (1u << UEV_SELECT_REASON_SIGNAL) |
			       (1u << UEV_SELECT_REASON_BAND);

		if (!cur_2ghz &&
		    signal_cur >= usteer_snr_to_signal(node_cur, config.band_steering_min_snr))
			return 0;
	}

	if (!config.signal_diff_threshold)
		return 0;

	return (int64_t)signal_new - signal_cur > (int64_t)config.signal_diff_threshold ?
		(1u << UEV_SELECT_REASON_SIGNAL) : 0;
}

static bool
above_load_threshold(struct usteer_node *node)
{
	return node->n_assoc >= config.load_kick_min_clients &&
	       node->load > config.load_kick_threshold;
}

static bool
has_better_load(struct usteer_node *node_cur, struct usteer_node *node_new)
{
	return above_load_threshold(node_cur) && !above_load_threshold(node_new);
}

bool
usteer_policy_node_below_max_assoc(struct usteer_node *node)
{
	return !node->max_assoc || node->n_assoc < node->max_assoc;
}

static bool
over_min_signal(struct usteer_node *node, int signal)
{
	if (config.min_snr && signal < usteer_snr_to_signal(node, config.min_snr))
		return false;

	if (config.roam_trigger_snr && signal < usteer_snr_to_signal(node, config.roam_trigger_snr))
		return false;
	
	return true;
}

static uint32_t
is_better_candidate(struct sta_info *si_cur, struct sta_info *si_new)
{
	struct usteer_node *current_node = si_cur->node;
	struct usteer_node *new_node = si_new->node;
	int new_signal = si_new->signal;
	uint32_t reasons = 0;

	if (new_node->disabled || new_signal == NO_SIGNAL ||
	    !usteer_policy_node_below_max_assoc(new_node))
		return 0;

	if (!over_min_signal(new_node, new_signal))
		return 0;

	if (below_assoc_threshold(current_node, new_node) &&
	    !below_assoc_threshold(new_node, current_node))
		reasons |= (1 << UEV_SELECT_REASON_NUM_ASSOC);

	reasons |= better_signal_strength(si_cur, si_new);

	if (has_better_load(current_node, new_node))
		reasons |= (1 << UEV_SELECT_REASON_LOAD);

	return reasons;
}

static struct sta_info *
find_better_candidate(struct sta_info *si_ref, struct uevent *ev, uint32_t required_criteria, uint64_t max_age)
{
	struct sta_info *si, *candidate = NULL;
	struct sta *sta = si_ref->sta;
	uint32_t reasons, candidate_reasons = 0;

	list_for_each_entry(si, &sta->nodes, list) {
		if (si == si_ref)
			continue;

		if (si->seen > current_time || usteer_elapsed(current_time, si->seen) > config.seen_policy_timeout)
			continue;

		if (strcmp(si->node->ssid, si_ref->node->ssid) != 0)
			continue;

		if (max_age && max_age < current_time - si->seen)
			continue;

		reasons = is_better_candidate(si_ref, si);
		if (!reasons)
			continue;

		if (!(reasons & required_criteria))
			continue;

		if (!candidate ||
		    ((reasons & (1 << UEV_SELECT_REASON_BAND)) &&
		     !(candidate_reasons & (1 << UEV_SELECT_REASON_BAND))) ||
		    ((reasons & (1 << UEV_SELECT_REASON_BAND)) ==
		     (candidate_reasons & (1 << UEV_SELECT_REASON_BAND)) &&
		     si->signal > candidate->signal)) {
			candidate = si;
			candidate_reasons = reasons;
		}
	}

	/* Attribute the decision to the selected candidate, not the last
	 * eligible entry visited by the loop. */
	if (ev && candidate) {
		ev->si_other = candidate;
		ev->select_reasons = candidate_reasons;
	}

	return candidate;
}

int
usteer_snr_to_signal(struct usteer_node *node, int snr)
{
	int noise = -95;

	if (snr < 0)
		return snr;

	if (node->noise)
		noise = node->noise;

	return noise + snr;
}

bool
usteer_check_request(struct sta_info *si, enum usteer_event_type type)
{
	struct uevent ev = {
		.si_cur = si,
	};
	int min_signal;
	bool ret = true;

	if (type == EVENT_TYPE_PROBE && !config.probe_steering)
		goto out;

	if (type == EVENT_TYPE_AUTH)
		goto out;

	if (type == EVENT_TYPE_ASSOC) {
		/* Check if assoc request has lower signal than min_signal.
		 * If this is the case, block assoc even when assoc steering is enabled.
		 *
		 * Otherwise, the client potentially ends up in a assoc - kick loop.
		 */
		if (config.min_snr && si->signal < usteer_snr_to_signal(si->node, config.min_snr)) {
			ev.reason = UEV_REASON_LOW_SIGNAL;
			ev.threshold.cur = si->signal;
			ev.threshold.ref = usteer_snr_to_signal(si->node, config.min_snr);
			ret = false;
			goto out;
		} else if (!config.assoc_steering) {
			goto out;
		}
	}

	min_signal = usteer_snr_to_signal(si->node, config.min_connect_snr);
	if (si->signal < min_signal) {
		ev.reason = UEV_REASON_LOW_SIGNAL;
		ev.threshold.cur = si->signal;
		ev.threshold.ref = min_signal;
		ret = false;
		goto out;
	}

	if (current_time - si->created < config.initial_connect_delay) {
		ev.reason = UEV_REASON_CONNECT_DELAY;
		ev.threshold.cur = current_time - si->created;
		ev.threshold.ref = config.initial_connect_delay;
		ret = false;
		goto out;
	}

	if (!find_better_candidate(si, &ev, UEV_SELECT_REASON_ALL, 0))
		goto out;

	ev.reason = UEV_REASON_BETTER_CANDIDATE;
	ev.node_cur = si->node;
	ret = false;

out:
	switch (type) {
	case EVENT_TYPE_PROBE:
		ev.type = ret ? UEV_PROBE_REQ_ACCEPT : UEV_PROBE_REQ_DENY;
		break;
	case EVENT_TYPE_ASSOC:
		ev.type = ret ? UEV_ASSOC_REQ_ACCEPT : UEV_ASSOC_REQ_DENY;
		break;
	case EVENT_TYPE_AUTH:
		ev.type = ret ? UEV_AUTH_REQ_ACCEPT : UEV_AUTH_REQ_DENY;
		break;
	default:
		break;
	}

	if (!ret && si->stats[type].blocked_cur >= config.max_retry_band) {
		ev.reason = UEV_REASON_RETRY_EXCEEDED;
		ev.threshold.cur = si->stats[type].blocked_cur;
		ev.threshold.ref = config.max_retry_band;
	}
	usteer_event(&ev);

	return ret;
}

static bool
is_more_kickable(struct sta_info *si_cur, struct sta_info *si_new)
{
	if (!si_cur)
		return true;

	if (si_new->kick_count > si_cur->kick_count)
		return false;

	return si_cur->signal > si_new->signal;
}

static void
usteer_roam_set_state(struct sta_info *si, enum roam_trigger_state state,
		      struct uevent *ev)
{
	/* NOP in case we remain idle */
	if (si->roam_state == state && si->roam_state == ROAM_TRIGGER_IDLE) {
		si->roam_tries = 0;
		return;
	}

	si->roam_event = current_time;

	if (si->roam_state == state) {
		si->roam_tries++;
	} else {
		si->roam_tries = 0;
	}

	si->roam_state = state;
	usteer_event(ev);
}

static void
usteer_roam_sm_start_scan(struct sta_info *si, struct uevent *ev)
{
	/* Start scanning in case we are not timeout-constrained or timeout has expired */
	if (!config.roam_scan_timeout ||
	    current_time > si->roam_scan_timeout_start + config.roam_scan_timeout) {
		usteer_roam_set_state(si, ROAM_TRIGGER_SCAN, ev);
		return;
	}

	/* We are currently in scan timeout / cooldown.
	 * Check if we are in ROAM_TRIGGER_IDLE state. Enter this state if not.
	 */
	if (si->roam_state == ROAM_TRIGGER_IDLE)
		return;

	/* Enter idle state */
	usteer_roam_set_state(si, ROAM_TRIGGER_IDLE, ev);
}

/* A disable/re-enable cycle must not resurrect a scan queued under
 * the previous configuration. No list mutation in the config callback. */
static uint64_t beacon_config_generation;
/* Process-local revision of accepted config transactions. */
uint64_t usteer_policy_config_generation;

void usteer_policy_invalidate_beacon_requests(void)
{
	beacon_config_generation++;
}

static void usteer_policy_process_beacon_requests(struct uloop_timeout *);
static struct uloop_timeout beacon_requests_timeout = {
	.cb = usteer_policy_process_beacon_requests,
};

static void
usteer_policy_schedule_beacon_requests(void)
{
	struct sta *sta;
	uint64_t next_time = UINT64_MAX;
	uint64_t delay;

	avl_for_each_element(&stations, sta, avl) {
		if (list_empty(&sta->beacon_requests))
			continue;

		if (sta->beacon_request_time < next_time)
			next_time = sta->beacon_request_time;
	}

	if (next_time == UINT64_MAX)
		return;

	usteer_update_time();
	delay = next_time > current_time ? next_time - current_time : 0;
	/* Keep the conversion safe even if an internal deadline is far ahead. */
	uloop_timeout_set(&beacon_requests_timeout, delay > INT32_MAX ? INT32_MAX : (int)delay);
}

/* Resolve the current association instead of retaining a node/STA-info
 * pointer across the paced delay. Object IDs alone can be reused. */
static bool
usteer_policy_beacon_target_known(const struct usteer_beacon_request *request)
{
	struct usteer_node *node;
	struct usteer_remote_node *rn;

	for_each_local_node(node) {
		if (node->channel == request->channel &&
		    node->op_class == request->op_class &&
		    !strcmp(node->ssid, request->ssid))
			return true;
	}
	for_each_remote_node(rn) {
		node = &rn->node;
		if (!node->disabled && node->channel == request->channel &&
		    node->op_class == request->op_class &&
		    !strcmp(node->ssid, request->ssid))
			return true;
	}
	return false;
}

static bool
usteer_policy_beacon_request_valid(struct sta *sta,
				   const struct usteer_beacon_request *request)
{
	struct sta_info *si;

	if (!request->source_context ||
	    request->config_generation != beacon_config_generation)
		return false;

	list_for_each_entry(si, &sta->nodes, list) {
		struct usteer_local_node *ln;

		if (si->node->type != NODE_TYPE_LOCAL)
			continue;
		ln = container_of(si->node, struct usteer_local_node, node);
		if (ln->obj_id != request->obj_id ||
		    si->node->telemetry_context != request->source_context)
			continue;
		return usteer_assoc_unchanged(si, request->association_epoch) &&
		       !strcmp(si->node->ssid, request->ssid) &&
		       usteer_sta_supports_beacon_measurement_mode(si, request->mode) &&
		       usteer_policy_beacon_target_known(request);
	}
	return false;
}

static void
usteer_policy_prune_beacon_requests(struct sta *sta)
{
	struct usteer_beacon_request *request, *tmp;

	list_for_each_entry_safe(request, tmp, &sta->beacon_requests, list) {
		if (usteer_policy_beacon_request_valid(sta, request))
			continue;
		list_del(&request->list);
		free(request);
	}
	if (list_empty(&sta->beacon_requests))
		sta->beacon_request_time = 0;
}

static void
usteer_policy_process_beacon_request(struct sta *sta)
{
	struct usteer_beacon_request *request;

	usteer_policy_prune_beacon_requests(sta);
	if (list_empty(&sta->beacon_requests))
		return;

	request = list_first_entry(&sta->beacon_requests,
				   struct usteer_beacon_request, list);
	list_del(&request->list);
	usteer_ubus_beacon_request(sta, request);
	free(request);

	if (list_empty(&sta->beacon_requests)) {
		sta->beacon_request_time = 0;
		return;
	}

	sta->beacon_request_time = current_time + config.roam_beacon_req_interval ;
}

/* Beacon reports are per BSS, so pace queued requests by interval, not reports. */
static void
usteer_policy_process_beacon_requests(struct uloop_timeout *)
{
	struct sta *sta;

	usteer_update_time();
	avl_for_each_element(&stations, sta, avl) {
		if (list_empty(&sta->beacon_requests) ||
		    sta->beacon_request_time > current_time)
			continue;

		usteer_policy_process_beacon_request(sta);
	}

	usteer_policy_schedule_beacon_requests();
}

static void
usteer_policy_add_beacon_request(struct sta_info *si, struct usteer_node *node,
				 enum usteer_beacon_measurement_mode mode,
				 struct list_head *requests)
{
	struct usteer_beacon_request *request;
	struct usteer_local_node *ln;

	if (node->disabled || !node->channel || !node->op_class)
		return;

	list_for_each_entry(request, requests, list)
		if (!strcmp(request->ssid, node->ssid) &&
		    request->channel == node->channel &&
		    request->op_class == node->op_class)
			return;

	request = calloc(1, sizeof(*request));
	if (!request) {
		MSG(INFO, "Failed to allocate beacon request for SSID %s on channel %d\n",
		    node->ssid, node->channel);
		return;
	}

	ln = container_of(si->node, struct usteer_local_node, node);
	request->obj_id = ln->obj_id;
	request->source_context = si->node->telemetry_context;
	request->association_epoch = si->association_epoch;
	request->config_generation = beacon_config_generation;
	memcpy(request->ssid, node->ssid, sizeof(request->ssid));
	request->channel = node->channel;
	request->op_class = node->op_class;
	request->mode = mode;
	list_add_tail(&request->list, requests);
}

static bool
usteer_policy_beacon_request_pending(struct sta *sta)
{
	if (list_empty(&sta->beacon_requests))
		return false;

	MSG(DEBUG, "Ignoring beacon request for station " MAC_ADDR_FMT
	    ": a request is already scheduled\n", MAC_ADDR_DATA(sta->addr));
	return true;
}

void
usteer_policy_trigger_client_scan(struct sta_info *si)
{
	struct usteer_beacon_request *request, *tmp;
	struct usteer_beacon_request full_scan = {};
	struct usteer_local_node *ln;
	struct usteer_remote_node *rn;
	struct usteer_node *node;
	enum usteer_beacon_measurement_mode mode;
	LIST_HEAD(requests);

	usteer_policy_prune_beacon_requests(si->sta);
	if (si->node->type != NODE_TYPE_LOCAL ||
	    !usteer_assoc_unchanged(si, si->association_epoch) ||
	    !si->node->telemetry_context ||
	    usteer_policy_beacon_request_pending(si->sta))
		return;

	usteer_update_time();
	if (usteer_sta_supports_beacon_measurement_mode(si, BEACON_MEASUREMENT_ACTIVE))
		mode = BEACON_MEASUREMENT_ACTIVE;
	else if (usteer_sta_supports_beacon_measurement_mode(si, BEACON_MEASUREMENT_TABLE))
		mode = BEACON_MEASUREMENT_TABLE;
	else {
		MSG(DEBUG, "STA does not support beacon measurement sta=" MAC_ADDR_FMT "\n",
			MAC_ADDR_DATA(si->sta->addr));
		return;
	}

	if (!config.roam_beacon_req_interval ) {
		ln = container_of(si->node, struct usteer_local_node, node);
		si->scan_band = !si->scan_band;
		full_scan.obj_id = ln->obj_id;
		full_scan.source_context = si->node->telemetry_context;
		full_scan.association_epoch = si->association_epoch;
		memcpy(full_scan.ssid, si->node->ssid, sizeof(full_scan.ssid));
		full_scan.channel = 0;
		full_scan.op_class = si->scan_band ? 1 : 12;
		full_scan.mode = mode;
		usteer_ubus_beacon_request(si->sta, &full_scan);
		return;
	}

	for_each_local_node(node) {
		if (strcmp(node->ssid, si->node->ssid))
			continue;

		usteer_policy_add_beacon_request(si, node, mode, &requests);
	}

	for_each_remote_node(rn) {
		node = &rn->node;
		if (strcmp(node->ssid, si->node->ssid))
			continue;

		usteer_policy_add_beacon_request(si, node, mode, &requests);
	}

	list_for_each_entry_safe(request, tmp, &requests, list)
		list_move_tail(&request->list, &si->sta->beacon_requests);

	if (!list_empty(&si->sta->beacon_requests)) {
		si->sta->beacon_request_time = current_time;
		usteer_policy_schedule_beacon_requests();
	}
}

/* A delayed request is sent through its original local hostapd object.
 * Invalidate only that source; another BSS's pending work may still be valid.
 * The global timer may wake once on an empty queue, but never sends from it. */
void
usteer_policy_cancel_beacon_requests(struct sta_info *si)
{
	struct usteer_beacon_request *request, *tmp;
	struct usteer_local_node *ln;
	struct sta *sta = si->sta;

	if (si->node->type != NODE_TYPE_LOCAL)
		return;

	ln = container_of(si->node, struct usteer_local_node, node);
	list_for_each_entry_safe(request, tmp, &sta->beacon_requests, list) {
		if (request->obj_id != ln->obj_id)
			continue;
		list_del(&request->list);
		free(request);
	}

	if (list_empty(&sta->beacon_requests))
		sta->beacon_request_time = 0;
}

void
usteer_policy_sta_cleanup(struct sta *sta)
{
	struct usteer_beacon_request *request, *tmp;

	list_for_each_entry_safe(request, tmp, &sta->beacon_requests, list) {
		list_del(&request->list);
		free(request);
	}
	sta->beacon_request_time = 0;
}

static struct sta_info *
usteer_roam_sm_found_better_node(struct sta_info *si, struct uevent *ev, enum roam_trigger_state next_state)
{
	uint64_t max_age = 2ULL * config.roam_scan_interval;
	struct sta_info *candidate;

	if (max_age > usteer_elapsed(current_time, si->roam_scan_start))
		max_age = usteer_elapsed(current_time, si->roam_scan_start);

	candidate = find_better_candidate(si, ev, (1 << UEV_SELECT_REASON_SIGNAL), max_age);
	if (candidate)
		usteer_roam_set_state(si, next_state, ev);

	return candidate;
}

static bool
usteer_roam_trigger_sm(struct usteer_local_node *ln, struct sta_info *si)
{
	struct sta_info *candidate;
	uint32_t disassoc_timer;
	uint32_t validity_period;
	struct uevent ev = {
		.si_cur = si,
	};

	switch (si->roam_state) {
	case ROAM_TRIGGER_SCAN:
		if (!si->roam_tries) {
			si->roam_scan_start = current_time;
		}

		/* Check if we've found a better node regardless of the scan-interval */
		if (usteer_roam_sm_found_better_node(si, &ev, ROAM_TRIGGER_SCAN_DONE))
			break;

		/* Only scan every scan-interval */
		if (usteer_elapsed(current_time, si->roam_event) < config.roam_scan_interval)
			break;

		/* Check if no node was found within roam_scan_tries tries */
		if (config.roam_scan_tries && si->roam_tries >= config.roam_scan_tries) {
			if (!config.roam_scan_timeout) {
				usteer_roam_set_state(si, ROAM_TRIGGER_SCAN_DONE, &ev);
			} else {
				/* Set timeout until roam_scans are paused */
				si->roam_scan_timeout_start = current_time;
				usteer_roam_set_state(si, ROAM_TRIGGER_IDLE, &ev);
			}
			break;
		}

		/* An async client snapshot may change association during RPC. */
		{
			uint64_t epoch = si->association_epoch;
			uint64_t generation = usteer_policy_config_generation;
			usteer_policy_trigger_client_scan(si);
			if (usteer_assoc_unchanged(si, epoch) &&
			    generation == usteer_policy_config_generation &&
			    si->sta->aggressiveness &&
			    (config.roam_scan_snr || config.roam_trigger_snr))
				usteer_roam_sm_start_scan(si, &ev);
		}
		break;

	case ROAM_TRIGGER_IDLE:
		usteer_roam_sm_start_scan(si, &ev);
		break;

	case ROAM_TRIGGER_SCAN_DONE:
		/* Roaming time over, switch back to ROAM_TRIGGER_IDLE */
		if (si->roam_transition_start && usteer_elapsed(current_time, si->roam_transition_start) > config.roam_kick_delay) {
			si->roam_transition_start = 0;
			usteer_roam_set_state(si, ROAM_TRIGGER_IDLE, &ev);
			break;
		}

		candidate = usteer_roam_sm_found_better_node(si, &ev, ROAM_TRIGGER_SCAN_DONE);
		/* Kick back in case no better node is found */
		if (!candidate) {
			si->diag_roam = DIAG_NO_TARGET;
			usteer_roam_set_state(si, ROAM_TRIGGER_IDLE, &ev);
			break;
		}

		if (!candidate->node->rrm_nr || !si->bss_transition) {
			si->diag_roam = !si->bss_transition ? DIAG_NO_BTM_SUPPORT : DIAG_NO_TARGET;
			usteer_roam_set_state(si, ROAM_TRIGGER_IDLE, &ev);
			break;
		}

		{
			uint64_t epoch = si->association_epoch;
			uint64_t generation = usteer_policy_config_generation;
			uint64_t deadline = usteer_deadline(current_time, config.roam_kick_delay);
			uint32_t aggression = si->sta->aggressiveness;
			int interval = usteer_local_node_get_beacon_interval(ln);
			bool imminent = aggression >= 2;
			int ret;

			validity_period = usteer_btm_validity(interval);
			disassoc_timer = aggression >= 3 ?
				usteer_btm_timer(current_time, deadline, interval) : 0;
			ret = usteer_ubus_bss_transition_request(si, 1, imminent,
				disassoc_timer, true, validity_period, candidate->node);
			if (!usteer_assoc_unchanged(si, epoch))
				break;
			si->diag_roam = ret ? DIAG_RPC_FAILED : DIAG_RPC_OK;
			si->roam_transition_request_validity_end = usteer_deadline(current_time, 10000);
			/* The transmitted BTM, not a later policy, must authorize
			 * a delayed local kick. Keep cooldown for actual RPCs. */
			if (!ret && si->bss_transition && aggression == 4 &&
			    si->sta->aggressiveness == aggression &&
			    generation == usteer_policy_config_generation &&
			    (config.roam_scan_snr || config.roam_trigger_snr)) {
				si->kick_time = deadline;
				si->kick_origin = USTEER_KICK_ROAM;
			}
			si->roam_transition_start = 0;
			usteer_roam_set_state(si, ROAM_TRIGGER_IDLE, &ev);
		}
		break;
	}

	return false;
}

enum usteer_diag_reason usteer_policy_roam_reason(struct sta_info *si, uint64_t *remaining)
{
	uint32_t cooldown = config.steer_reject_timeout;
	uint64_t age;
	*remaining = 0;
	if (si->connected != STA_CONNECTED) return DIAG_NOT_CONNECTED;
	if (si->node->disabled) return DIAG_NODE_DISABLED;
	if (si->signal == NO_SIGNAL) return DIAG_UNKNOWN_SIGNAL;
	if (!si->sta->aggressiveness) return DIAG_AGGRESSION_DISABLED;
	if (si->kick_time) {
		*remaining = usteer_elapsed(si->kick_time, current_time);
		return DIAG_PENDING_KICK;
	}
	if (current_time < si->roam_transition_request_validity_end) {
		*remaining = si->roam_transition_request_validity_end - current_time;
		return DIAG_VALIDITY;
	}
	if (!si->bss_transition_response.status_code && cooldown < config.roam_kick_delay)
		cooldown = config.roam_kick_delay;
	if (usteer_btm_cooldown(current_time, si->bss_transition_response.timestamp, cooldown)) {
		*remaining = cooldown - usteer_elapsed(current_time, si->bss_transition_response.timestamp);
		return DIAG_RESPONSE_COOLDOWN;
	}
	age = usteer_elapsed(current_time, si->roam_kick);
	if (si->roam_kick && age < config.roam_trigger_interval) {
		*remaining = config.roam_trigger_interval - age;
		return DIAG_KICK_COOLDOWN;
	}
	age = usteer_elapsed(current_time, si->connected_since);
	if (!si->connected_since || age < config.roam_trigger_interval) {
		*remaining = si->connected_since ? config.roam_trigger_interval - age : 0;
		return DIAG_CONNECTION_AGE;
	}
	return DIAG_ELIGIBLE;
}

bool usteer_policy_can_perform_roam(struct sta_info *si)
{
	uint64_t remaining;
	return usteer_policy_roam_reason(si, &remaining) == DIAG_ELIGIBLE;
}

static bool
usteer_local_node_roam_sm_active(struct sta_info *si, int min_signal)
{
	uint64_t remaining;
	si->diag_roam_time = current_time;
	si->diag_roam = usteer_policy_roam_reason(si, &remaining);
	if (si->diag_roam != DIAG_ELIGIBLE)
		return false;

	/* Signal has to be below scan / roam threshold */
	if (si->signal >= min_signal) {
		si->diag_roam = DIAG_SIGNAL_ABOVE_TRIGGER;
		return false;
	}

	return true;
}

static void
usteer_local_node_roam_check(struct usteer_local_node *ln, struct uevent *ev)
{
	struct sta_info *si;
	int min_signal;

	if (config.roam_scan_snr)
		min_signal = config.roam_scan_snr;
	else if (config.roam_trigger_snr)
		min_signal = config.roam_trigger_snr;
	else
		return;

	usteer_update_time();
	min_signal = usteer_snr_to_signal(&ln->node, min_signal);

	list_for_each_entry(si, &ln->node.sta_info, node_list) {
		if (!usteer_local_node_roam_sm_active(si, min_signal)) {
			usteer_roam_set_state(si, ROAM_TRIGGER_IDLE, ev);
			continue;
		}

		/*
		 * If the state machine kicked a client, other clients should wait
		 * until the next turn
		 */
		if (usteer_roam_trigger_sm(ln, si))
			return;
	}
}

static void
usteer_local_node_snr_kick(struct usteer_local_node *ln)
{
	unsigned int min_count = DIV_ROUND_UP(config.min_snr_kick_delay, config.local_sta_update);
	struct uevent ev = {
		.node_local = &ln->node,
	};
	struct sta_info *si;
	int min_signal;

	if (!config.min_snr)
		return;

	min_signal = usteer_snr_to_signal(&ln->node, config.min_snr);
	ev.threshold.ref = min_signal;

	list_for_each_entry(si, &ln->node.sta_info, node_list) {
		if (si->connected != STA_CONNECTED)
			continue;

		if (si->signal >= min_signal) {
			si->below_min_snr = 0;
			continue;
		} else {
			si->below_min_snr++;
		}

		if (si->below_min_snr <= min_count)
			continue;

		ev.type = UEV_SIGNAL_KICK;
		ev.threshold.cur = si->signal;
		ev.count = si->kick_count;
		usteer_event(&ev);

		usteer_ubus_kick_client(si, KICK_REASON_UNSPECIFIED);
		return;
	}
}

static void
usteer_local_node_load_kick(struct usteer_local_node *ln)
{
	struct usteer_node *node = &ln->node;
	struct sta_info *kick1 = NULL, *kick2 = NULL;
	struct sta_info *candidate = NULL;
	struct sta_info *si;
	struct uevent ev = {
		.node_local = &ln->node,
	};
	unsigned int min_count = DIV_ROUND_UP(config.load_kick_delay, config.local_sta_update);

	if (!config.load_kick_enabled || !config.load_kick_threshold ||
	    !config.load_kick_delay)
		return;

	if (node->load < config.load_kick_threshold) {
		if (!ln->load_thr_count)
			return;

		ln->load_thr_count = 0;
		ev.type = UEV_LOAD_KICK_RESET;
		ev.threshold.cur = node->load;
		ev.threshold.ref = config.load_kick_threshold;
		goto out;
	}

	if (++ln->load_thr_count <= min_count) {
		if (ln->load_thr_count > 1)
			return;

		ev.type = UEV_LOAD_KICK_TRIGGER;
		ev.threshold.cur = node->load;
		ev.threshold.ref = config.load_kick_threshold;
		goto out;
	}

	ln->load_thr_count = 0;
	if (node->n_assoc < config.load_kick_min_clients) {
		ev.type = UEV_LOAD_KICK_MIN_CLIENTS;
		ev.threshold.cur = node->n_assoc;
		ev.threshold.ref = config.load_kick_min_clients;
		goto out;
	}

	list_for_each_entry(si, &ln->node.sta_info, node_list) {
		struct sta_info *tmp;

		if (si->connected != STA_CONNECTED)
			continue;

		if (is_more_kickable(kick1, si))
			kick1 = si;

		tmp = find_better_candidate(si, NULL, (1 << UEV_SELECT_REASON_LOAD), 0);
		if (!tmp)
			continue;

		if (is_more_kickable(kick2, si)) {
			kick2 = si;
			candidate = tmp;
		}
	}

	if (!kick1) {
		ev.type = UEV_LOAD_KICK_NO_CLIENT;
		goto out;
	}

	if (kick2)
		kick1 = kick2;

	kick1->kick_count++;

	ev.type = UEV_LOAD_KICK_CLIENT;
	ev.si_cur = kick1;
	ev.si_other = candidate;
	ev.count = kick1->kick_count;

	usteer_ubus_kick_client(kick1, config.load_kick_reason_code);

out:
	usteer_event(&ev);
}

static void
usteer_local_node_perform_kick(struct usteer_local_node *ln)
{
	struct sta_info *si;

	list_for_each_entry(si, &ln->node.sta_info, node_list) {
		if (!usteer_pending_kick_allowed(si)) {
			usteer_pending_kick_cancel(si);
			continue;
		}
		if (si->kick_time > current_time)
			continue;

		usteer_ubus_kick_client(si, KICK_REASON_BSS_TRANSITION);
	}
}

void
usteer_local_node_kick(struct usteer_local_node *ln)
{
	struct uevent ev = {
		.node_local = &ln->node,
	};

	usteer_local_node_perform_kick(ln);

	usteer_local_node_snr_kick(ln);
	usteer_local_node_load_kick(ln);
	usteer_local_node_roam_check(ln, &ev);
}
