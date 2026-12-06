/* SPDX-License-Identifier: GPL-2.0-only */
#include "telemetry.h"
#include <stddef.h>
#include <string.h>

/* Fixed global ring of observations, no station/node pointers or timers.
 * RPC can dispatch nested notifications; an ID rather than a pointer is
 * retained across ubus_invoke. Pending requests are never treated as success. */
static struct usteer_measurement_request history[USTEER_REQUEST_CAPACITY];
static uint32_t count, next;
static uint64_t sequence, overwritten, evicted_until;
static uint64_t last_target_ms;
static bool target_attempted;

static uint32_t window(enum usteer_measurement_source source)
{
	return source == MEAS_SOURCE_LINK ? USTEER_LINK_WINDOW_MS : USTEER_BEACON_WINDOW_MS;
}
static bool same_key(const struct usteer_measurement_request *r,
		    const uint8_t mac[6], const uint8_t receiver[6])
{
	return !memcmp(r->mac, mac, 6) && !memcmp(r->receiver, receiver, 6);
}

uint32_t usteer_request_count(void) { return count; }
uint64_t usteer_request_overwritten(void) { return overwritten; }
uint64_t usteer_request_evicted_until(void) { return evicted_until; }

const struct usteer_measurement_request *usteer_request_at(uint32_t index)
{
	if (index >= count)
		return NULL;
	return &history[(next + USTEER_REQUEST_CAPACITY - count + index) % USTEER_REQUEST_CAPACITY];
}

uint64_t usteer_request_begin(enum usteer_measurement_source source,
	const uint8_t mac[6], const uint8_t receiver[6], const char *ssid,
	uint32_t mode, uint32_t op_class, uint32_t channel, uint32_t duration, uint64_t now)
{
	struct usteer_measurement_request *r = &history[next];
	uint64_t end;
	if ((unsigned int)source >= MEAS_SOURCE_COUNT || sequence == UINT64_MAX)
		return 0;
	if (count == USTEER_REQUEST_CAPACITY) {
		end = r->sent_ms > UINT64_MAX - window(r->source) ?
			UINT64_MAX : r->sent_ms + window(r->source);
		if (end > evicted_until)
			evicted_until = end;
		overwritten++;
	} else {
		count++;
	}
	memset(r, 0, sizeof(*r));
	r->id = ++sequence;
	r->sent_ms = now;
	r->source = source;
	memcpy(r->mac, mac, 6);
	memcpy(r->receiver, receiver, 6);
	if (ssid)
		strncpy(r->ssid, ssid, sizeof(r->ssid) - 1);
	r->mode = mode;
	r->op_class = op_class;
	r->channel = channel;
	r->duration = duration;
	next = (next + 1) % USTEER_REQUEST_CAPACITY;
	return r->id;
}

bool usteer_target_rate_ready(uint64_t now)
{
	return !target_attempted || (now >= last_target_ms && now - last_target_ms >= USTEER_TARGET_INTERVAL_MS);
}

bool usteer_target_recent_beacon(const uint8_t mac[6], const uint8_t receiver[6], uint64_t now)
{
	uint32_t i;
	const struct usteer_measurement_request *r;
	if (overwritten && now < evicted_until)
		return true;
	for (i = 0; i < count; i++) {
		r = usteer_request_at(i);
		if (r->source == MEAS_SOURCE_BEACON && same_key(r, mac, receiver) &&
		    (now < r->sent_ms || now - r->sent_ms < USTEER_BEACON_WINDOW_MS))
			return true;
	}
	return false;
}

uint64_t usteer_request_begin_target(const uint8_t mac[6], const uint8_t receiver[6],
	const uint8_t target[6], const char *ssid, uint32_t mode, uint32_t op_class,
	uint32_t channel, uint32_t duration, uint64_t now)
{
	struct usteer_measurement_request *r;
	uint64_t id;
	if (!usteer_target_rate_ready(now) || usteer_target_recent_beacon(mac, receiver, now))
		return 0;
	id = usteer_request_begin(MEAS_SOURCE_BEACON, mac, receiver, ssid, mode, op_class, channel, duration, now);
	if (!id)
		return 0;
	r = &history[(next + USTEER_REQUEST_CAPACITY - 1) % USTEER_REQUEST_CAPACITY];
	r->directed = true;
	memcpy(r->target_bssid, target, 6);
	last_target_ms = now;
	target_attempted = true;
	return id;
}

void usteer_request_observe(uint64_t id, bool flagged)
{
	uint32_t i;
	for (i = 0; i < count; i++) {
		struct usteer_measurement_request *r = &history[(next + USTEER_REQUEST_CAPACITY - count + i) % USTEER_REQUEST_CAPACITY];
		if (r->id != id || !r->directed || !r->rpc_complete || r->rpc_status ||
		    r->invalidated || r->ap_context_invalidated)
			continue;
		if (r->compatible_reports != UINT32_MAX)
			r->compatible_reports++;
		if (flagged && r->flagged_reports != UINT32_MAX)
			r->flagged_reports++;
		return;
	}
}

/* Record only unique scope-compatible observations seen before RPC completion.
 * Never promote these to confirmed responses or rewrite reception evidence. */
void usteer_request_observe_pending(uint64_t id)
{
	uint32_t i;
	for (i = 0; id && i < count; i++) {
		struct usteer_measurement_request *r = &history[(next + USTEER_REQUEST_CAPACITY - count + i) % USTEER_REQUEST_CAPACITY];
		if (r->id != id || r->rpc_complete || r->invalidated || r->ap_context_invalidated)
			continue;
		if (r->pending_reports != UINT32_MAX)
			r->pending_reports++;
		return;
	}
}

const char *usteer_request_pending_outcome(uint64_t id)
{
	uint32_t i;
	for (i = 0; id && i < count; i++) {
		const struct usteer_measurement_request *r = usteer_request_at(i);
		if (r->id != id)
			continue;
		if (r->invalidated)
			return "association_invalidated";
		if (r->ap_context_invalidated)
			return "ap_context_invalidated";
		if (!r->rpc_complete)
			return "pending";
		return r->rpc_status ? "rpc_failed" : "rpc_succeeded_unverified";
	}
	return "history_unavailable";
}

void usteer_request_finish(uint64_t id, int rpc_status)
{
	uint32_t i;
	if (!id)
		return;
	for (i = 0; i < count; i++) {
		struct usteer_measurement_request *r = &history[(next + USTEER_REQUEST_CAPACITY - count + i) % USTEER_REQUEST_CAPACITY];
		if (r->id == id) {
			r->rpc_status = rpc_status;
			r->rpc_complete = true;
			return;
		}
	}
}

void usteer_request_invalidate(const uint8_t mac[6], const uint8_t receiver[6])
{
	uint32_t i;
	for (i = 0; i < count; i++) {
		struct usteer_measurement_request *r = &history[(next + USTEER_REQUEST_CAPACITY - count + i) % USTEER_REQUEST_CAPACITY];
		if (same_key(r, mac, receiver))
			r->invalidated = true;
	}
}

void usteer_request_invalidate_ap(const uint8_t bssid[6], const char *ssid)
{
	uint32_t i;
	for (i = 0; i < count; i++) {
		struct usteer_measurement_request *r = &history[(next + USTEER_REQUEST_CAPACITY - count + i) % USTEER_REQUEST_CAPACITY];
		if (!memcmp(r->receiver, bssid, 6) ||
		    (r->directed && !memcmp(r->target_bssid, bssid, 6)) ||
		    (!r->directed && r->source == MEAS_SOURCE_BEACON &&
		     ssid && ssid[0] && !strcmp(r->ssid, ssid)))
			r->ap_context_invalidated = true;
	}
}

/* Normalize only equal, known 20 MHz primary frequencies with a specific
 * channel. Wildcard or ambiguous classes retain strict raw matching.
 * Link token=1 is consistent with the inspected hostapd, never unique. */
static int scope_match(const struct usteer_measurement_request *r,
	const uint8_t target[6], const char *target_ssid, const struct usteer_report_metadata *m)
{
	if (!m || m->malformed)
		return -1;
	if (r->source == MEAS_SOURCE_LINK) {
		if (memcmp(r->receiver, target, 6))
			return 0;
		if (!usteer_report_has(m, REPORT_DIALOG_TOKEN))
			return -1;
		return m->value[REPORT_DIALOG_TOKEN] == 1;
	}
	if (r->directed && memcmp(r->target_bssid, target, 6))
		return 0;
	if (!target_ssid || strcmp(r->ssid, target_ssid))
		return 0;
	if (r->op_class > 255 || r->channel > 255 || r->duration > 65535 || r->mode > 2)
		return -1;
	if ((r->op_class && !usteer_report_has(m, REPORT_OP_CLASS)) ||
	    (r->channel && !usteer_report_has(m, REPORT_CHANNEL)))
		return -1;
	if (r->channel && m->value[REPORT_CHANNEL] != r->channel)
		return 0;
	if (r->op_class && m->value[REPORT_OP_CLASS] != r->op_class) {
		int f = usteer_primary_freq(r->op_class, r->channel);
		if (!f || f != usteer_report_primary_freq(m))
			return 0;
	}
	return 1;
}

struct usteer_correlation usteer_request_correlate(enum usteer_measurement_source source,
	const uint8_t mac[6], const uint8_t receiver[6], const uint8_t target[6],
	const char *target_ssid, const struct usteer_report_metadata *metadata, uint64_t now)
{
	struct usteer_correlation result = { .status = CORRELATION_NO_HISTORY };
	const struct usteer_measurement_request *r, *match = NULL;
	bool key_seen = false, outside = false, uncertain = false, mismatch = false;
	uint32_t i;
	int scope;

	for (i = 0; i < count; i++) {
		r = usteer_request_at(i);
		if (r->source != source || !same_key(r, mac, receiver))
			continue;
		key_seen = true;
		if (now < r->sent_ms || now - r->sent_ms >= window(source)) {
			outside = true;
			continue;
		}
		scope = scope_match(r, target, target_ssid, metadata);
		if (scope < 0) {
			uncertain = true;
			continue;
		}
		if (!scope) {
			mismatch = true;
			continue;
		}
		result.candidates++;
		match = r;
	}
	/* Eviction may hide a matching request still inside its window. */
	if (overwritten && now < evicted_until)
		result.status = CORRELATION_HISTORY_INCOMPLETE;
	else if (result.candidates > 1)
		result.status = CORRELATION_AMBIGUOUS;
	else if (uncertain)
		result.status = CORRELATION_INSUFFICIENT_METADATA;
	else if (match) {
		if (match->invalidated)
			result.status = CORRELATION_ASSOCIATION_INVALIDATED;
		else if (match->ap_context_invalidated)
			result.status = CORRELATION_AP_CONTEXT_INVALIDATED;
		else if (!match->rpc_complete || match->rpc_status) {
			result.status = CORRELATION_RPC_UNCONFIRMED;
			if (!match->rpc_complete)
				result.pending_request_id = match->id;
		} else {
			result.status = CORRELATION_COMPATIBLE;
			result.request_id = match->id;
			result.request_sent_ms = match->sent_ms;
			result.requested_mode = match->mode;
		}
	} else if (mismatch)
		result.status = CORRELATION_SCOPE_MISMATCH;
	else if (outside)
		result.status = CORRELATION_OUTSIDE_WINDOW;
	else if (key_seen)
		result.status = CORRELATION_INSUFFICIENT_METADATA;
	return result;
}

const char *usteer_correlation_name(enum usteer_correlation_status status)
{
	static const char *const names[CORRELATION_STATUS_COUNT] = {
		[CORRELATION_NO_HISTORY] = "no_local_request",
		[CORRELATION_COMPATIBLE] = "compatible",
		[CORRELATION_AMBIGUOUS] = "ambiguous",
		[CORRELATION_OUTSIDE_WINDOW] = "outside_window",
		[CORRELATION_SCOPE_MISMATCH] = "scope_mismatch",
		[CORRELATION_INSUFFICIENT_METADATA] = "insufficient_metadata",
		[CORRELATION_RPC_UNCONFIRMED] = "rpc_unconfirmed",
		[CORRELATION_ASSOCIATION_INVALIDATED] = "association_invalidated",
		[CORRELATION_HISTORY_INCOMPLETE] = "history_incomplete",
		[CORRELATION_AP_CONTEXT_INVALIDATED] = "ap_context_invalidated",
	};
	return (unsigned int)status < CORRELATION_STATUS_COUNT ? names[status] : "unknown";
}
