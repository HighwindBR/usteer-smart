#ifdef USTEER_OBSERVER_LAB
#include "observer/daemon_lifetime.h"
#include "observer/r24_input.h"
#endif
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
 *   Copyright (C) 2021 David Bauer <mail@david-bauer.net> 
 */

#include "usteer.h"
#include "node.h"
#include <string.h>

LIST_HEAD(measurements);
static struct usteer_timeout_queue tq;

int
usteer_measurement_get_rssi(struct usteer_measurement_report *report)
{
	/* Apple devices always set the RSNI to 0, while
	 * it should be set to 255 in case RSNI is unavailable.
	 *
	 * For them, RCPI seems to be calculated as RCPI = 255 + (RSSI)
	 */

	if (!report->rsni)
		return report->rcpi - 255;

	return (report->rcpi / 2) - 110;
}

void
usteer_measurement_report_node_cleanup(struct usteer_node *node)
{
	struct usteer_measurement_report *mr, *tmp;

	list_for_each_entry_safe(mr, tmp, &node->measurements, node_list)
		usteer_measurement_report_del(mr);
}

void
usteer_measurement_report_sta_cleanup(struct sta *sta)
{
	struct usteer_measurement_report *mr, *tmp;

	list_for_each_entry_safe(mr, tmp, &sta->measurements, sta_list)
		usteer_measurement_report_del(mr);
}

struct usteer_measurement_report *
usteer_measurement_report_get(struct sta *sta, struct usteer_node *node, bool create)
{
	struct usteer_measurement_report *mr;

	list_for_each_entry(mr, &sta->measurements, sta_list) {
		if (mr->node == node)
			return mr;
	}

	if (!create)
		return NULL;

	mr = calloc(1, sizeof(*mr));
	if (!mr)
		return NULL;

	/* Set node & add to nodes list */
	mr->node = node;
	list_add(&mr->node_list, &node->measurements);

	/* Set sta & add to STAs list */
	mr->sta = sta;
	list_add(&mr->sta_list, &sta->measurements);

	/* Add to Measurement list */
	list_add(&mr->list, &measurements);

	/* Set measurement expiration */
	usteer_timeout_set(&tq, &mr->timeout, config.measurement_report_timeout);

	return mr;
}

struct usteer_measurement_report *
usteer_measurement_report_add(struct sta *sta, struct usteer_node *node,
			      uint8_t rcpi, uint8_t rsni, uint64_t timestamp)
{
	struct usteer_measurement_report *mr = usteer_measurement_report_get(sta, node, true);

	if (!mr)
		return NULL;

	mr->timestamp = timestamp;
	mr->rsni = rsni;
	mr->rcpi = rcpi;

	/* Reset timeout */
	usteer_timeout_set(&tq, &mr->timeout, config.measurement_report_timeout);

	return mr;
}

/* Keep hostapd field names and wire types as exposed by OpenWrt ubus.c.
 * parent-tsf is only u16 in that API; do not reconstruct the missing bits. */
static const struct {
	const char *name;
	enum usteer_measurement_source source;
	enum blobmsg_type type;
	uint64_t max;
} report_fields[REPORT_FIELD_COUNT] = {
	[REPORT_OP_CLASS] = { "op-class", MEAS_SOURCE_BEACON, BLOBMSG_TYPE_INT16, 255 },
	[REPORT_CHANNEL] = { "channel", MEAS_SOURCE_BEACON, BLOBMSG_TYPE_INT16, 255 },
	[REPORT_START_TIME] = { "start-time", MEAS_SOURCE_BEACON, BLOBMSG_TYPE_INT64, UINT64_MAX },
	[REPORT_DURATION] = { "duration", MEAS_SOURCE_BEACON, BLOBMSG_TYPE_INT16, 65535 },
	[REPORT_INFO] = { "report-info", MEAS_SOURCE_BEACON, BLOBMSG_TYPE_INT16, 255 },
	[REPORT_ANTENNA] = { "antenna-id", MEAS_SOURCE_BEACON, BLOBMSG_TYPE_INT16, 255 },
	[REPORT_PARENT_TSF] = { "parent-tsf", MEAS_SOURCE_BEACON, BLOBMSG_TYPE_INT16, 65535 },
	[REPORT_MODE] = { "rep-mode", MEAS_SOURCE_BEACON, BLOBMSG_TYPE_INT16, 255 },
	[REPORT_DIALOG_TOKEN] = { "dialog-token", MEAS_SOURCE_LINK, BLOBMSG_TYPE_INT16, 255 },
	[REPORT_RX_ANTENNA] = { "rx-antenna-id", MEAS_SOURCE_LINK, BLOBMSG_TYPE_INT16, 255 },
	[REPORT_TX_ANTENNA] = { "tx-antenna-id", MEAS_SOURCE_LINK, BLOBMSG_TYPE_INT16, 255 },
};

void usteer_telemetry_parse_metadata(enum usteer_measurement_source source,
				    struct blob_attr *msg, struct usteer_report_metadata *metadata)
{
	struct blob_attr *attr;
	int rem;
	unsigned int i;
	uint64_t value;

	memset(metadata, 0, sizeof(*metadata));
	if (!msg || (unsigned int)source >= MEAS_SOURCE_COUNT)
		goto malformed;
	blob_for_each_attr(attr, msg, rem) {
		if (!blobmsg_check_attr_len(attr, true, rem))
			goto malformed;
		for (i = 0; i < REPORT_FIELD_COUNT; i++) {
			if (report_fields[i].source != source ||
			    strcmp(blobmsg_name(attr), report_fields[i].name))
				continue;
			if (blobmsg_type(attr) != report_fields[i].type ||
			    usteer_report_has(metadata, i))
				goto malformed;
			value = report_fields[i].type == BLOBMSG_TYPE_INT64 ?
				blobmsg_get_u64(attr) : blobmsg_get_u16(attr);
			if (value > report_fields[i].max)
				goto malformed;
			metadata->value[i] = value;
			metadata->present |= 1U << i;
			break;
		}
	}
	if (rem)
		goto malformed;
	return;
malformed:
	memset(metadata, 0, sizeof(*metadata));
	metadata->malformed = true;
}

/* A repeat is only a hint, never proof of a duplicate frame. No token is
 * available for a beacon report in the examined hostapd API. */
static bool telemetry_possible_repeat(const struct usteer_telemetry_sample *s,
				      const struct usteer_report_metadata *m,
				      const struct usteer_node *receiver,
				      const struct usteer_node *target,
				      enum usteer_measurement_source source,
				      uint16_t rcpi, uint16_t rsni)
{
	return source == MEAS_SOURCE_BEACON && s->present && m &&
		!m->malformed && !s->metadata.malformed &&
		usteer_report_has(m, REPORT_START_TIME) && m->value[REPORT_START_TIME] &&
		usteer_report_has(m, REPORT_CHANNEL) &&
		usteer_report_has(m, REPORT_DURATION) &&
		s->metadata.present == m->present &&
		!memcmp(s->metadata.value, m->value, sizeof(m->value)) &&
		!memcmp(s->receiver_bssid, receiver->bssid, 6) &&
		!memcmp(s->target_bssid, target->bssid, 6) &&
		s->rcpi == rcpi && s->rsni == rsni;
}

/* Keep a short exact-signature history independent of AP context. A delayed
 * old signature must not acquire the newer AP/association generation. */
static void telemetry_remember_beacon(struct usteer_measurement_report *mr,
	const struct usteer_telemetry_sample *s)
{
	struct usteer_beacon_signature *p;
	if (!s->present || s->metadata.malformed ||
	    !usteer_report_has(&s->metadata, REPORT_START_TIME) ||
	    !s->metadata.value[REPORT_START_TIME] ||
	    !usteer_report_has(&s->metadata, REPORT_CHANNEL) ||
	    !usteer_report_has(&s->metadata, REPORT_DURATION))
		return;
	p = &mr->previous_beacon[mr->previous_beacon_next];
	*p = (struct usteer_beacon_signature){
		.present = true, .metadata = s->metadata, .rcpi = s->rcpi, .rsni = s->rsni
	};
	memcpy(p->receiver_bssid, s->receiver_bssid, 6);
	memcpy(p->target_bssid, s->target_bssid, 6);
	mr->previous_beacon_next = (mr->previous_beacon_next + 1) % USTEER_BEACON_PREVIOUS_CAPACITY;
}

static bool telemetry_displaced_repeat(const struct usteer_measurement_report *mr,
	const struct usteer_report_metadata *m, const struct usteer_node *receiver,
	const struct usteer_node *target, uint16_t rcpi, uint16_t rsni)
{
	unsigned int i;
	if (!m || m->malformed)
		return false;
	for (i = 0; i < USTEER_BEACON_PREVIOUS_CAPACITY; i++) {
		const struct usteer_beacon_signature *p = &mr->previous_beacon[i];
		if (p->present && p->rcpi == rcpi && p->rsni == rsni &&
		    p->metadata.present == m->present &&
		    !memcmp(p->metadata.value, m->value, sizeof(m->value)) &&
		    !memcmp(p->receiver_bssid, receiver->bssid, 6) &&
		    !memcmp(p->target_bssid, target->bssid, 6))
			return true;
	}
	return false;
}

/* IDs are unique across observed node lifetimes within this daemon. On
 * exhaustion fail closed (zero), rather than reuse an old generation. */
static uint64_t context_sequence;
static uint64_t context_next(void)
{
	return context_sequence == UINT64_MAX ? 0 : ++context_sequence;
}

void usteer_telemetry_context_changed(struct usteer_node *node)
{
	struct sta_info *si;
#ifdef USTEER_OBSERVER_LAB
	if (node->type == NODE_TYPE_LOCAL)
		obs_daemon_gap();
#endif
	/* Called before mutation, so requests referring to the OLD identity
	 * are invalidated. Wildcard requests on the old SSID are conservative. */
	usteer_request_invalidate_ap(node->bssid, node->ssid);
	node->telemetry_context = context_next();
	list_for_each_entry(si, &node->sta_info, node_list)
		usteer_uplink_clear(&si->uplink);
}

static void context_ensure(struct usteer_node *node)
{
	if (!node->telemetry_context)
		node->telemetry_context = context_next();
}

/* Match the exact receiver at reception, and a unique local BSSID later. */
static struct sta_info *telemetry_receiver(struct sta *sta, const uint8_t bssid[6])
{
	struct sta_info *si, *match = NULL;
	list_for_each_entry(si, &sta->nodes, list) {
		if (si->node->type != NODE_TYPE_LOCAL ||
		    memcmp(si->node->bssid, bssid, 6))
			continue;
		if (match)
			return NULL;
		match = si;
	}
	return match;
}

static bool telemetry_connected(const struct sta_info *si, int freq)
{
	return si && !si->node->disabled && si->connected == STA_CONNECTED &&
		si->node->freq == freq;
}

static bool telemetry_receiver_context(const struct usteer_telemetry_sample *s,
	const struct sta_info *si)
{
	return si && s->receiver_context && si->node->telemetry_context == s->receiver_context &&
		si->node->freq == s->receiver_freq && !si->node->disabled;
}

static bool telemetry_association(const struct usteer_telemetry_sample *s,
	const struct sta_info *si)
{
	return telemetry_connected(si, s->receiver_freq) &&
		telemetry_receiver_context(s, si) && si->association_epoch == s->association_epoch;
}

void usteer_telemetry_invalidate(struct sta *sta, const uint8_t receiver[6])
{
	struct usteer_measurement_report *mr;
	unsigned int i;
	list_for_each_entry(mr, &sta->measurements, sta_list) {
		for (i = 0; i < MEAS_SOURCE_COUNT; i++) {
			struct usteer_telemetry_sample *s = &mr->samples[i];
			if (s->present && !memcmp(s->receiver_bssid, receiver, 6))
				s->association_invalidated = true;
		}
	}
}

/* New telemetry retains both report types, without changing legacy consumers. */
struct usteer_measurement_report *
usteer_telemetry_add(struct sta *sta, struct usteer_node *target,
		    struct usteer_node *receiver, enum usteer_measurement_source source,
		    uint16_t rcpi, uint16_t rsni, uint64_t timestamp,
		    const struct usteer_report_metadata *metadata)
{
	struct usteer_measurement_report *mr;
	struct usteer_telemetry_sample *s;
	struct sta_info *si;

	if ((unsigned int)source >= MEAS_SOURCE_COUNT || !receiver ||
	    !usteer_telemetry_octets(rcpi, rsni))
		return NULL;
	mr = usteer_measurement_report_add(sta, target, rcpi, rsni, timestamp);
	if (!mr)
		return NULL;
	context_ensure(target);
	context_ensure(receiver);
	si = telemetry_receiver(sta, receiver->bssid);
	s = &mr->samples[source];
	/* Do not refresh first reception, association context or correlation on
	 * a possible replay. Preserve legacy projection/timeout above. */
	if (telemetry_possible_repeat(s, metadata, receiver, target, source, rcpi, rsni)) {
		s->possible_repeat = true;
		if (s->possible_repeat_count != UINT32_MAX)
			s->possible_repeat_count++;
		if (timestamp > s->last_received_ms)
			s->last_received_ms = timestamp;
		return mr;
	}
	if (source == MEAS_SOURCE_BEACON) {
		if (telemetry_displaced_repeat(mr, metadata, receiver, target, rcpi, rsni)) {
			if (mr->displaced_repeat_count != UINT32_MAX)
				mr->displaced_repeat_count++;
			if (timestamp > mr->last_displaced_repeat_ms)
				mr->last_displaced_repeat_ms = timestamp;
			return mr;
		}
		telemetry_remember_beacon(mr, s);
	}
	s->possible_repeat = false;
	s->possible_repeat_count = 0;
	if (metadata)
		s->metadata = *metadata;
	else
		memset(&s->metadata, 0, sizeof(s->metadata));
	s->correlation = usteer_request_correlate(source, sta->addr, receiver->bssid,
		target->bssid, target->ssid, metadata, timestamp);
	if (s->correlation.status == CORRELATION_COMPATIBLE)
		usteer_request_observe(s->correlation.request_id,
			metadata && usteer_report_has(metadata, REPORT_MODE) && metadata->value[REPORT_MODE]);
	if (s->correlation.pending_request_id)
		usteer_request_observe_pending(s->correlation.pending_request_id);
	s->present = true;
	s->received_ms = timestamp;
	s->last_received_ms = timestamp;
	s->rcpi = rcpi;
	s->rsni = rsni;
	s->freq = target->freq;
	s->receiver_freq = receiver->freq;
	s->target_context = target->telemetry_context;
	s->receiver_context = receiver->telemetry_context;
	s->receiver_connected_at_receive = si && si->node == receiver &&
		telemetry_connected(si, receiver->freq);
	s->association_epoch = s->receiver_connected_at_receive ? si->association_epoch : 0;
	s->association_invalidated = false;
	memcpy(s->receiver_bssid, receiver->bssid, 6);
	memcpy(s->target_bssid, target->bssid, 6);
#ifdef USTEER_OBSERVER_LAB
	/* Only the new-report acceptance path, not either repeat return. */
	obs_daemon_downlink_capture(mr,si,(unsigned int)source);
#endif
	return mr;
}

static uint32_t telemetry_quality(struct usteer_measurement_report *mr,
	enum usteer_measurement_source source, uint64_t now)
{
	const struct usteer_telemetry_sample *s = &mr->samples[source];
	struct sta_info *si = telemetry_receiver(mr->sta, s->receiver_bssid);
	uint32_t flags = usteer_quality_flags(s, source, now, config.measurement_report_timeout,
		telemetry_association(s, si),
		s->target_context && mr->node->telemetry_context == s->target_context &&
		!mr->node->disabled && mr->node->freq == s->freq &&
		!memcmp(mr->node->bssid, s->target_bssid, 6));
	if (s->present && !telemetry_receiver_context(s, si))
		flags |= QUALITY_RECEIVER_CONTEXT;
	return flags;
}

#ifdef USTEER_OBSERVER_LAB
static bool downlink_resolve(struct usteer_measurement_report *mr,
    unsigned int source,uint64_t now,struct obs_downlink_capture *out,
    struct sta_info **receiver)
{
    if(!out) return false;
    memset(out,0,sizeof(*out));
    if(receiver) *receiver=NULL;
    if(!obs_daemon_ready() || !mr || source>=MEAS_SOURCE_COUNT || !mr->sta) return false;
    struct sta_info *si=telemetry_receiver(mr->sta,mr->samples[source].receiver_bssid);
    if(!obs_daemon_downlink_bound(mr,si,source,now,out)) return false;
    /* Preserve original capture identity even if repeat/quality is limited.
     * A caller must NOT treat provenance success as quality or scope. */
    out->quality_flags=telemetry_quality(mr,(enum usteer_measurement_source)source,now);
    if(receiver) *receiver=si;
    return true;
}
bool obs_daemon_downlink_read(struct usteer_measurement_report *mr,
    unsigned int source,uint64_t now,struct obs_downlink_capture *out)
{
    return downlink_resolve(mr,source,now,out,NULL);
}
static bool current_collection_context(const struct sta_info *si,
    const struct usteer_node *target,struct obs_context *out)
{
    struct obs_life_entry e;
    uint64_t session=obs_daemon_session();
    if(!si || !target || !obs_daemon_read(session,si->observer_id,&e) ||
        !e.epoch || si->connected!=STA_CONNECTED ||
        !obs_daemon_collection_ready(e.ap)) return false;
    *out=(struct obs_context){
        .session=session,.client=e.client,.lifecycle=e.id,.epoch=e.epoch,
        .receiver={e.ap,si->node->telemetry_context,si->node->freq},
        .target={target->observer_id,target->telemetry_context,target->freq},
        .settled=true,.associated=true,.local_scope=false};
    return true;
}
bool obs_daemon_uplink_observation(const struct sta_info *si,uint64_t now,
    struct obs_r24_observation *out)
{
    if(!out) return false;
    memset(out,0,sizeof(*out));
    struct obs_uplink_capture x;
    struct obs_r24_binding b={0};
    if(!obs_daemon_uplink_read(si,now,&x) ||
        !current_collection_context(si,si->node,&b.current)) return false;
    b.captured=(struct obs_context){
        .session=x.session,.client=x.client,.lifecycle=x.entry,.epoch=x.epoch,
        .receiver={x.ap,x.context,x.frequency},.target={x.ap,x.context,x.frequency},
        .settled=true,.associated=true,.local_scope=false};
    b.captured_ms=x.collected_ms; b.capture_id=x.capture_id; b.capture_bound=true;
    b.captured_legacy_epoch=x.legacy_epoch; b.current_legacy_epoch=si->association_epoch;
    b.legacy_epochs_bound=true;
    uint64_t ttl=(uint64_t)config.local_sta_update*3;
    if(ttl>OBS_UPLINK_CAPTURE_TTL_MS) ttl=OBS_UPLINK_CAPTURE_TTL_MS;
    *out=obs_r24_uplink_observation(&si->uplink,&b,now,ttl);
    return true;
}
bool obs_daemon_downlink_observation(struct usteer_measurement_report *mr,
    unsigned int source,uint64_t now,struct obs_r24_observation *out)
{
    if(!out) return false;
    memset(out,0,sizeof(*out));
    struct obs_downlink_capture x;
    struct sta_info *si=NULL;
    struct obs_r24_binding b={0};
    if(!downlink_resolve(mr,source,now,&x,&si) ||
        !current_collection_context(si,mr->node,&b.current)) return false;
    b.captured=(struct obs_context){
        .session=x.session,.client=x.client,.lifecycle=x.entry,.epoch=x.epoch,
        .receiver={x.receiver,x.receiver_context,x.receiver_freq},
        .target={x.target,x.target_context,x.target_freq},
        .settled=true,.associated=true,.local_scope=false};
    b.captured_ms=x.received_ms; b.capture_id=x.capture_id; b.capture_bound=true;
    b.captured_legacy_epoch=x.legacy_epoch; b.current_legacy_epoch=si->association_epoch;
    b.legacy_epochs_bound=true;
    /* Original sample addresses were verified against live objects by
     * downlink_resolve. Temporary only; never exported or retained here. */
    const struct usteer_telemetry_sample *s=&mr->samples[source];
    memcpy(b.receiver_bssid,s->receiver_bssid,6);
    memcpy(b.target_bssid,s->target_bssid,6);
    uint32_t ttl=config.measurement_report_timeout;
    if(ttl>OBS_DOWNLINK_CAPTURE_TTL_MS) ttl=OBS_DOWNLINK_CAPTURE_TTL_MS;
    *out=obs_r24_downlink_observation(s,(enum usteer_measurement_source)source,
        &b,now,ttl,true,x.quality_flags);
    return true;
}
#endif

/* A failed nested-open must never be followed by a close. Check every
 * serializer operation and discard the whole reply on error. */
#define TELEMETRY_ADD(expr) do { if ((expr) < 0) return false; } while (0)

/* Geometric growth, capped before allocation. Uses libubox's grow contract:
 * minlen is extra capacity needed; libubox repairs its head after realloc. */
static bool telemetry_buffer_grow_checked(struct blob_buf *b, int minlen, bool *budget)
{
	unsigned int required, capacity;
	void *p;
	if (minlen < 0 || b->buflen < 0 ||
	    (unsigned int)b->buflen > USTEER_TELEMETRY_MAX_BYTES)
		return false;
	if ((unsigned int)minlen > USTEER_TELEMETRY_MAX_BYTES - (unsigned int)b->buflen) {
		if (budget)
			*budget = true;
		return false;
	}
	required = (unsigned int)b->buflen + (unsigned int)minlen;
	capacity = b->buflen ? (unsigned int)b->buflen * 2U : 1024U;
	if (capacity < required)
		capacity = required;
	if (capacity > USTEER_TELEMETRY_MAX_BYTES)
		capacity = USTEER_TELEMETRY_MAX_BYTES;
	p = realloc(b->buf, capacity);
	if (!p)
		return false;
	b->buf = p;
	b->buflen = capacity;
	return true;
}

static bool telemetry_buffer_grow(struct blob_buf *b, int minlen)
{
	return telemetry_buffer_grow_checked(b, minlen, NULL);
}

static bool telemetry_response_grow(struct blob_buf *b, int minlen)
{
	struct usteer_telemetry_response *r = container_of(b, struct usteer_telemetry_response, buf);
	return telemetry_buffer_grow_checked(b, minlen, &r->budget_exceeded);
}

bool usteer_telemetry_buffer_init(struct blob_buf *b)
{
	b->grow = telemetry_buffer_grow;
	return blob_buf_init(b, 0) == 0;
}

static bool telemetry_quality_dump(struct blob_buf *b, struct usteer_measurement_report *mr,
	enum usteer_measurement_source source, uint64_t now)
{
	static const struct { uint32_t bit; const char *name; } reasons[] = {
		{ QUALITY_STALE, "receive_age_expired" },
		{ QUALITY_CLOCK, "invalid_receive_clock" },
		{ QUALITY_RCPI_INVALID, "invalid_rcpi" },
		{ QUALITY_RCPI_CENSORED, "censored_rcpi" },
		{ QUALITY_RSNI_ZERO, "rsni_zero_ambiguous" },
		{ QUALITY_RSNI_UNAVAILABLE, "rsni_unavailable" },
		{ QUALITY_RSNI_CENSORED, "censored_rsni" },
		{ QUALITY_METADATA, "insufficient_or_malformed_metadata" },
		{ QUALITY_REPORT_FLAGS, "nonzero_report_mode" },
		{ QUALITY_REPEAT, "possible_repeat" },
		{ QUALITY_CORRELATION, "no_unique_compatible_request" },
		{ QUALITY_ASSOCIATION, "association_not_established_or_invalidated" },
		{ QUALITY_TARGET, "target_context_changed_or_unknown" },
		{ QUALITY_SOURCE, "unknown_source" },
		{ QUALITY_REPORT_FREQUENCY, "report_primary_frequency_unresolved_or_mismatched" },
		{ QUALITY_RECEIVER_CONTEXT, "receiver_ap_context_changed_or_unknown" },
	};
	const struct usteer_telemetry_sample *s = &mr->samples[source];
	uint32_t flags = telemetry_quality(mr, source, now);
	struct sta_info *si = telemetry_receiver(mr->sta, s->receiver_bssid);
	struct usteer_calibration_evidence e;
	void *q, *a, *c;
	unsigned int i;

	q = blobmsg_open_table(b, "quality");
	if (!q)
		return false;
	TELEMETRY_ADD(blobmsg_add_string(b, "status", usteer_quality_status(flags)));
	TELEMETRY_ADD(blobmsg_add_string(b, "calibration", "uncalibrated"));
	TELEMETRY_ADD(blobmsg_add_string(b, "rf_sample_age", "unknown"));
	TELEMETRY_ADD(blobmsg_add_u8(b, "receiver_connected_at_receive", s->receiver_connected_at_receive));
	TELEMETRY_ADD(blobmsg_add_u8(b, "receiver_connected_now",
		telemetry_connected(si, si ? si->node->freq : 0)));
	TELEMETRY_ADD(blobmsg_add_u8(b, "association_context_matches", telemetry_association(s, si)));
	TELEMETRY_ADD(blobmsg_add_u8(b, "association_invalidated", s->association_invalidated));
	a = blobmsg_open_array(b, "limitations");
	if (!a)
		return false;
	for (i = 0; i < ARRAY_SIZE(reasons); i++)
		if (flags & reasons[i].bit)
			TELEMETRY_ADD(blobmsg_add_string(b, NULL, reasons[i].name));
	blobmsg_close_array(b, a);
	blobmsg_close_table(b, q);

	if (source != MEAS_SOURCE_BEACON)
		return true;
	e = usteer_calibration_compare(s, &mr->samples[MEAS_SOURCE_LINK], flags,
		telemetry_quality(mr, MEAS_SOURCE_LINK, now));
	c = blobmsg_open_table(b, "calibration_evidence");
	if (!c)
		return false;
	TELEMETRY_ADD(blobmsg_add_string(b, "status", e.comparable ? "same_link_consistency_only" : "not_comparable"));
	TELEMETRY_ADD(blobmsg_add_u8(b, "calibrated", false));
	TELEMETRY_ADD(blobmsg_add_u32(b, "receive_gap_limit_ms", USTEER_COMPARISON_WINDOW_MS));
	if (e.comparable) {
		TELEMETRY_ADD(blobmsg_add_u64(b, "receive_gap_ms", e.receive_gap_ms));
		TELEMETRY_ADD(blobmsg_add_u32(b, "standard_minus_link_db_x2", e.standard_difference_x2));
		TELEMETRY_ADD(blobmsg_add_u32(b, "alternative_minus_link_db_x2", e.alternative_difference_x2));
	}
	blobmsg_close_table(b, c);
	return true;
}

static bool telemetry_sample_dump(struct blob_buf *b, struct usteer_measurement_report *mr,
				  enum usteer_measurement_source source, uint64_t now)
{
	const struct usteer_telemetry_sample *s = &mr->samples[source];
	bool valid_rcpi = usteer_telemetry_rcpi_valid(s->rcpi);
	bool fresh = usteer_telemetry_fresh(s, now, config.measurement_report_timeout);
	void *t, *metadata;
	unsigned int i;

	if (!s->present)
		return true;
	t = blobmsg_open_table(b, NULL);
	if (!t)
		return false;
	TELEMETRY_ADD(blobmsg_printf(b, "mac", MAC_ADDR_FMT, MAC_ADDR_DATA(mr->sta->addr)));
	TELEMETRY_ADD(blobmsg_add_string(b, "direction", "downlink"));
	TELEMETRY_ADD(blobmsg_add_string(b, "source", source == MEAS_SOURCE_BEACON ? "beacon_report" : "link_report"));
	TELEMETRY_ADD(blobmsg_add_string(b, "target_node", usteer_node_name(mr->node)));
	TELEMETRY_ADD(blobmsg_printf(b, "target_bssid", MAC_ADDR_FMT, MAC_ADDR_DATA(s->target_bssid)));
	TELEMETRY_ADD(blobmsg_printf(b, "receiver_bssid", MAC_ADDR_FMT, MAC_ADDR_DATA(s->receiver_bssid)));
	/* Legacy name retained: it is AP frequency at reception, NOT RF report. */
	TELEMETRY_ADD(blobmsg_add_u32(b, "target_freq_mhz", s->freq));
	TELEMETRY_ADD(blobmsg_add_u32(b, "target_freq_at_receive_mhz", s->freq));
	TELEMETRY_ADD(blobmsg_add_u32(b, "target_freq_current_mhz", mr->node->freq));
	TELEMETRY_ADD(blobmsg_add_u32(b, "receiver_freq_at_receive_mhz", s->receiver_freq));
	TELEMETRY_ADD(blobmsg_add_u64(b, "target_context_at_receive", s->target_context));
	TELEMETRY_ADD(blobmsg_add_u64(b, "target_context_current", mr->node->telemetry_context));
	TELEMETRY_ADD(blobmsg_add_u64(b, "receiver_context_at_receive", s->receiver_context));
	TELEMETRY_ADD(blobmsg_add_u64(b, "association_epoch_at_receive", s->association_epoch));
	{
		struct sta_info *si = telemetry_receiver(mr->sta, s->receiver_bssid);
		int rf = source == MEAS_SOURCE_BEACON ? usteer_report_primary_freq(&s->metadata) : 0;
		if (si) {
			TELEMETRY_ADD(blobmsg_add_u64(b, "receiver_context_current", si->node->telemetry_context));
			TELEMETRY_ADD(blobmsg_add_u64(b, "association_epoch_current", si->association_epoch));
			TELEMETRY_ADD(blobmsg_add_u32(b, "receiver_freq_current_mhz", si->node->freq));
		}
		if (rf)
			TELEMETRY_ADD(blobmsg_add_u32(b, "report_primary_freq_mhz", rf));
		TELEMETRY_ADD(blobmsg_add_string(b, "report_frequency_status",
			source == MEAS_SOURCE_LINK ? "not_reported" :
			!rf ? "unresolved" : rf == s->freq ? "matches_ap_at_receive" : "mismatch_at_receive"));
	}
	TELEMETRY_ADD(blobmsg_add_u64(b, "received_ms", s->received_ms));
	TELEMETRY_ADD(blobmsg_add_u64(b, "last_received_ms", s->last_received_ms));
	if (now >= s->last_received_ms)
		TELEMETRY_ADD(blobmsg_add_u64(b, "last_receive_age_ms", now - s->last_received_ms));
	TELEMETRY_ADD(blobmsg_add_u32(b, "possible_repeat_count", s->possible_repeat_count));
	if (source == MEAS_SOURCE_BEACON) {
		TELEMETRY_ADD(blobmsg_add_u32(b, "previous_beacon_capacity", USTEER_BEACON_PREVIOUS_CAPACITY));
		TELEMETRY_ADD(blobmsg_add_u32(b, "displaced_possible_repeat_count", mr->displaced_repeat_count));
		if (mr->displaced_repeat_count)
			TELEMETRY_ADD(blobmsg_add_u64(b, "last_displaced_possible_repeat_ms", mr->last_displaced_repeat_ms));
	}
	/* Reception timestamp is not the measurement timestamp (table cache, etc.). */
	TELEMETRY_ADD(blobmsg_add_u8(b, "receive_time_valid", now >= s->received_ms));
	if (now >= s->received_ms)
		TELEMETRY_ADD(blobmsg_add_u64(b, "receive_age_ms", now - s->received_ms));
	TELEMETRY_ADD(blobmsg_add_u8(b, "fresh", fresh));
	TELEMETRY_ADD(blobmsg_add_u32(b, "rcpi_raw", s->rcpi));
	TELEMETRY_ADD(blobmsg_add_u32(b, "rsni_raw", s->rsni));
	TELEMETRY_ADD(blobmsg_add_string(b, "rcpi_status", s->rcpi == 255 ? "unavailable" :
		!valid_rcpi ? "reserved" : s->rcpi == 0 ? "lower_bound" :
		s->rcpi == 220 ? "upper_bound" : "in_range"));
	TELEMETRY_ADD(blobmsg_add_string(b, "rsni_status", s->rsni == 255 ? "unavailable" :
		s->rsni == 0 ? "zero_ambiguous" : s->rsni == 254 ? "upper_bound" : "in_range"));
	if (valid_rcpi)
		TELEMETRY_ADD(blobmsg_add_u32(b, "standard_rcpi_dbm_x2", usteer_telemetry_rcpi_dbm_x2(s->rcpi)));
	if (s->rsni != 255)
		TELEMETRY_ADD(blobmsg_add_u32(b, "standard_rsni_db_x2", usteer_telemetry_rsni_db_x2(s->rsni)));
	if (s->rsni == 0 && valid_rcpi)
		TELEMETRY_ADD(blobmsg_add_u32(b, "legacy_alternative_dbm", (int)s->rcpi - 255));
	TELEMETRY_ADD(blobmsg_add_string(b, "interpretation", !valid_rcpi ? "invalid_rcpi" :
		s->rsni == 0 ? "ambiguous" :
		s->rcpi == 0 || s->rcpi == 220 ? "censored" : "standard_unverified"));
	/* The snapshot records the evidence available at report reception. */
	TELEMETRY_ADD(blobmsg_add_string(b, "correlation", "unverified"));
	TELEMETRY_ADD(blobmsg_add_string(b, "correlation_status", usteer_correlation_name(s->correlation.status)));
	TELEMETRY_ADD(blobmsg_add_u8(b, "correlation_verified", false));
	TELEMETRY_ADD(blobmsg_add_u32(b, "correlation_candidates", s->correlation.candidates));
	if (s->correlation.pending_request_id) {
		TELEMETRY_ADD(blobmsg_add_u64(b, "pending_request_id_at_receive", s->correlation.pending_request_id));
		TELEMETRY_ADD(blobmsg_add_string(b, "pending_request_outcome_current",
			usteer_request_pending_outcome(s->correlation.pending_request_id)));
	}
	if (s->correlation.status == CORRELATION_COMPATIBLE) {
		TELEMETRY_ADD(blobmsg_add_u64(b, "compatible_request_id", s->correlation.request_id));
		TELEMETRY_ADD(blobmsg_add_u64(b, "compatible_request_sent_ms", s->correlation.request_sent_ms));
		if (source == MEAS_SOURCE_BEACON)
			TELEMETRY_ADD(blobmsg_add_u32(b, "compatible_requested_mode", s->correlation.requested_mode));
	}
	if (source == MEAS_SOURCE_BEACON)
		TELEMETRY_ADD(blobmsg_add_string(b, "request_mode", "unknown"));
	TELEMETRY_ADD(blobmsg_add_u8(b, "possible_repeat", s->possible_repeat));
	TELEMETRY_ADD(blobmsg_add_string(b, "metadata_status", s->metadata.malformed ? "malformed" :
		s->metadata.present ? "partial_or_present" : "absent"));
	metadata = blobmsg_open_table(b, "report_metadata");
	if (!metadata)
		return false;
	for (i = 0; i < REPORT_FIELD_COUNT; i++) {
		if (!usteer_report_has(&s->metadata, i))
			continue;
		if (report_fields[i].type == BLOBMSG_TYPE_INT64)
			TELEMETRY_ADD(blobmsg_add_u64(b, report_fields[i].name, s->metadata.value[i]));
		else
			TELEMETRY_ADD(blobmsg_add_u32(b, report_fields[i].name, s->metadata.value[i]));
	}
	blobmsg_close_table(b, metadata);
	if (source == MEAS_SOURCE_BEACON && usteer_report_has(&s->metadata, REPORT_MODE)) {
		uint64_t mode = s->metadata.value[REPORT_MODE];
		TELEMETRY_ADD(blobmsg_add_u8(b, "report_late", !!(mode & 1)));
		TELEMETRY_ADD(blobmsg_add_u8(b, "report_incapable", !!(mode & 2)));
		TELEMETRY_ADD(blobmsg_add_u8(b, "report_refused", !!(mode & 4)));
	}
	if (!telemetry_quality_dump(b, mr, source, now))
		return false;
	/* Never authorize steering from an uncalibrated report. */
	TELEMETRY_ADD(blobmsg_add_u8(b, "steering_eligible", false));
	blobmsg_close_table(b, t);
	return true;
}

struct telemetry_page {
	uint32_t offset, skip, count, limit;
	bool more;
};

static struct telemetry_page telemetry_page_init(uint32_t offset, uint32_t limit)
{
	return (struct telemetry_page){ .offset = offset, .skip = offset, .limit = limit };
}

/* Call only for a matching, present row. Stop at the first extra match. */
static bool telemetry_page_take(struct telemetry_page *p)
{
	if (p->skip) {
		p->skip--;
		return false;
	}
	if (p->count == p->limit) {
		p->more = true;
		return false;
	}
	p->count++;
	return true;
}

static bool telemetry_page_dump(struct blob_buf *b, const char *name,
	const struct telemetry_page *p)
{
	void *t = blobmsg_open_table(b, name);
	if (!t)
		return false;
	TELEMETRY_ADD(blobmsg_add_u32(b, "offset", p->offset));
	TELEMETRY_ADD(blobmsg_add_u32(b, "returned", p->count));
	TELEMETRY_ADD(blobmsg_add_u8(b, "has_more", p->more));
	if (p->more)
		TELEMETRY_ADD(blobmsg_add_u64(b, "next_offset", (uint64_t)p->offset + p->count));
	blobmsg_close_table(b, t);
	return true;
}

static bool telemetry_query_match(const struct usteer_telemetry_query *q,
	const uint8_t mac[6], const uint8_t bssid[6])
{
	return (!q->filter_mac || !memcmp(q->mac, mac, 6)) &&
		(!q->filter_bssid || !memcmp(q->bssid, bssid, 6));
}

static bool telemetry_request_dump(struct blob_buf *b, uint64_t now,
	const struct usteer_telemetry_query *q, struct telemetry_page *page)
{
	const struct usteer_measurement_request *r;
	void *table, *a, *t;
	uint32_t i;
	table = blobmsg_open_table(b, "request_history");
	if (!table)
		return false;
	TELEMETRY_ADD(blobmsg_add_u32(b, "capacity", USTEER_REQUEST_CAPACITY));
	TELEMETRY_ADD(blobmsg_add_u64(b, "overwritten", usteer_request_overwritten()));
	TELEMETRY_ADD(blobmsg_add_u64(b, "evicted_until_ms", usteer_request_evicted_until()));
	TELEMETRY_ADD(blobmsg_add_u32(b, "link_window_ms", USTEER_LINK_WINDOW_MS));
	TELEMETRY_ADD(blobmsg_add_u32(b, "beacon_window_ms", USTEER_BEACON_WINDOW_MS));
	a = blobmsg_open_array(b, "requests");
	if (!a)
		return false;
	for (i = 0; i < usteer_request_count(); i++) {
		r = usteer_request_at(i);
		if (!telemetry_query_match(q, r->mac, r->receiver))
			continue;
		if (!telemetry_page_take(page)) {
			if (page->more)
				break;
			continue;
		}
		t = blobmsg_open_table(b, NULL);
		if (!t)
			return false;
		TELEMETRY_ADD(blobmsg_add_u64(b, "id", r->id));
		TELEMETRY_ADD(blobmsg_add_u64(b, "sent_ms", r->sent_ms));
		TELEMETRY_ADD(blobmsg_printf(b, "mac", MAC_ADDR_FMT, MAC_ADDR_DATA(r->mac)));
		TELEMETRY_ADD(blobmsg_printf(b, "receiver_bssid", MAC_ADDR_FMT, MAC_ADDR_DATA(r->receiver)));
		TELEMETRY_ADD(blobmsg_add_string(b, "source", r->source == MEAS_SOURCE_BEACON ? "beacon_request" : "link_request"));
		TELEMETRY_ADD(blobmsg_add_u8(b, "rpc_complete", r->rpc_complete));
		TELEMETRY_ADD(blobmsg_add_u32(b, "pending_reports", r->pending_reports));
		if (r->rpc_complete)
			TELEMETRY_ADD(blobmsg_add_u32(b, "rpc_status", r->rpc_status));
		TELEMETRY_ADD(blobmsg_add_u8(b, "association_invalidated", r->invalidated));
		TELEMETRY_ADD(blobmsg_add_u8(b, "ap_context_invalidated", r->ap_context_invalidated));
		if (r->source == MEAS_SOURCE_BEACON) {
			TELEMETRY_ADD(blobmsg_add_string(b, "ssid", r->ssid));
			TELEMETRY_ADD(blobmsg_add_u32(b, "requested_mode", r->mode));
			TELEMETRY_ADD(blobmsg_add_u32(b, "requested_op_class", r->op_class));
			TELEMETRY_ADD(blobmsg_add_u32(b, "requested_channel", r->channel));
			TELEMETRY_ADD(blobmsg_add_u32(b, "requested_duration_tu", r->duration));
			TELEMETRY_ADD(blobmsg_add_string(b, "requested_bssid_scope", r->directed ? "specific" : "wildcard"));
			if (r->directed) {
				TELEMETRY_ADD(blobmsg_printf(b, "requested_bssid", MAC_ADDR_FMT, MAC_ADDR_DATA(r->target_bssid)));
				TELEMETRY_ADD(blobmsg_add_u32(b, "compatible_reports", r->compatible_reports));
				TELEMETRY_ADD(blobmsg_add_u32(b, "flagged_reports", r->flagged_reports));
				TELEMETRY_ADD(blobmsg_add_string(b, "observation_status",
					r->invalidated ? "association_invalidated" :
					r->ap_context_invalidated ? "ap_context_invalidated" :
					!r->rpc_complete || r->rpc_status ? "rpc_unconfirmed" :
					r->compatible_reports ? "compatible_report_observed" :
					r->pending_reports ? "pending_report_observed_unverified" :
					now < r->sent_ms ? "clock_invalid" :
					now - r->sent_ms >= USTEER_BEACON_WINDOW_MS ?
					"no_compatible_report_observed" : "awaiting_compatible_report"));
			}
		}
		blobmsg_close_table(b, t);
	}
	blobmsg_close_array(b, a);
	blobmsg_close_table(b, table);
	return true;
}

static bool telemetry_dump_page(struct blob_buf *b, uint64_t now,
	const struct usteer_telemetry_query *query, uint32_t requested)
{
	struct usteer_measurement_report *mr;
	struct usteer_node *node;
	struct sta_info *si;
	void *a, *t;
	struct usteer_telemetry_query q = *query;
	struct telemetry_page up, down, requests;
	unsigned int source;
	if (!q.limit || q.limit > USTEER_TELEMETRY_MAX_LIMIT)
		q.limit = USTEER_TELEMETRY_DEFAULT_LIMIT;
	up = telemetry_page_init(q.uplink_offset, q.limit);
	down = telemetry_page_init(q.downlink_offset, q.limit);
	requests = telemetry_page_init(q.request_offset, q.limit);

	TELEMETRY_ADD(blobmsg_add_u32(b, "schema_version", 1));
	TELEMETRY_ADD(blobmsg_add_u64(b, "monotonic_ms", now));
	TELEMETRY_ADD(blobmsg_add_u32(b, "report_ttl_ms", config.measurement_report_timeout));
	/* Observation freshness uses three station polling intervals, no policy threshold. */
	TELEMETRY_ADD(blobmsg_add_u64(b, "uplink_collection_ttl_ms", (uint64_t)config.local_sta_update * 3));
	TELEMETRY_ADD(blobmsg_add_string(b, "mode", "observation_only"));
	TELEMETRY_ADD(blobmsg_add_u8(b, "target_measurement_enabled", config.target_measurement_enabled));
	TELEMETRY_ADD(blobmsg_add_u32(b, "target_measurement_global_interval_ms", USTEER_TARGET_INTERVAL_MS));
	TELEMETRY_ADD(blobmsg_add_string(b, "target_measurement_trigger", "manual_only"));
	if (!telemetry_request_dump(b, now, &q, &requests))
		return false;
	a = blobmsg_open_array(b, "uplink");
	if (!a)
		return false;
	for_each_local_node(node) {
		list_for_each_entry(si, &node->sta_info, node_list) {
			if (si->connected != STA_CONNECTED ||
			    !telemetry_query_match(&q, si->sta->addr, node->bssid))
				continue;
			if (!telemetry_page_take(&up)) {
				if (up.more)
					break;
				continue;
			}
			t = blobmsg_open_table(b, NULL);
			if (!t)
				return false;
			TELEMETRY_ADD(blobmsg_printf(b, "mac", MAC_ADDR_FMT, MAC_ADDR_DATA(si->sta->addr)));
			TELEMETRY_ADD(blobmsg_add_string(b, "direction", "uplink"));
			TELEMETRY_ADD(blobmsg_add_string(b, "source", "ap_station_signal"));
			TELEMETRY_ADD(blobmsg_add_string(b, "node", usteer_node_name(node)));
			TELEMETRY_ADD(blobmsg_printf(b, "bssid", MAC_ADDR_FMT, MAC_ADDR_DATA(node->bssid)));
			TELEMETRY_ADD(blobmsg_add_u32(b, "freq_mhz", node->freq));
			TELEMETRY_ADD(blobmsg_add_u64(b, "ap_context", node->telemetry_context));
			TELEMETRY_ADD(blobmsg_add_u64(b, "association_epoch", si->association_epoch));
			/* Preserve the legacy projection, but never mistake a retained
			 * pre-disconnect signal for a newly collected sample. */
			TELEMETRY_ADD(blobmsg_add_u8(b, "signal_valid", si->signal != NO_SIGNAL));
			if (si->signal != NO_SIGNAL)
				TELEMETRY_ADD(blobmsg_add_u32(b, "signal_dbm", si->signal));
			TELEMETRY_ADD(blobmsg_add_string(b, "sample_age", "unknown"));
			TELEMETRY_ADD(blobmsg_add_string(b, "collection_source",
				si->uplink.source == UPLINK_SOURCE_NL80211_AVG ? "nl80211_signal_avg" :
				si->uplink.source == UPLINK_SOURCE_AP_EVENT ? "ap_event_signal" : "unknown"));
			TELEMETRY_ADD(blobmsg_add_u8(b, "collection_present", si->uplink.source != UPLINK_SOURCE_NONE));
			if (si->uplink.source != UPLINK_SOURCE_NONE) {
				TELEMETRY_ADD(blobmsg_add_u32(b, "collected_signal_dbm", si->uplink.signal_dbm));
				TELEMETRY_ADD(blobmsg_add_u64(b, "collected_ms", si->uplink.collected_ms));
				TELEMETRY_ADD(blobmsg_add_u8(b, "collection_time_valid", now >= si->uplink.collected_ms));
				if (now >= si->uplink.collected_ms)
					TELEMETRY_ADD(blobmsg_add_u64(b, "collection_age_ms", now - si->uplink.collected_ms));
			}
			TELEMETRY_ADD(blobmsg_add_u8(b, "collection_fresh",
				usteer_uplink_fresh(&si->uplink, now, (uint64_t)config.local_sta_update * 3)));
			TELEMETRY_ADD(blobmsg_add_u8(b, "steering_eligible", false));
			blobmsg_close_table(b, t);
		}
		if (up.more)
			break;
	}
	blobmsg_close_array(b, a);
	a = blobmsg_open_array(b, "downlink");
	if (!a)
		return false;
	list_for_each_entry(mr, &measurements, list) {
		for (source = 0; source < MEAS_SOURCE_COUNT; source++) {
			const struct usteer_telemetry_sample *s = &mr->samples[source];
			if (!s->present || !telemetry_query_match(&q, mr->sta->addr, s->target_bssid))
				continue;
			if (!telemetry_page_take(&down)) {
				if (down.more)
					break;
				continue;
			}
			if (!telemetry_sample_dump(b, mr, source, now))
				return false;
		}
		if (down.more)
			break;
	}
	blobmsg_close_array(b, a);
	t = blobmsg_open_table(b, "pagination");
	if (!t)
		return false;
	TELEMETRY_ADD(blobmsg_add_u32(b, "limit_per_array", q.limit));
	TELEMETRY_ADD(blobmsg_add_u32(b, "requested_limit_per_array", requested));
	TELEMETRY_ADD(blobmsg_add_u8(b, "budget_limited", q.limit < requested));
	TELEMETRY_ADD(blobmsg_add_u32(b, "max_limit_per_array", USTEER_TELEMETRY_MAX_LIMIT));
	TELEMETRY_ADD(blobmsg_add_u32(b, "max_blob_bytes", USTEER_TELEMETRY_MAX_BYTES));
	TELEMETRY_ADD(blobmsg_add_string(b, "consistency", "live_best_effort"));
	TELEMETRY_ADD(blobmsg_add_string(b, "bssid_filter_scope", "uplink_ap_downlink_target_request_receiver"));
	if (!telemetry_page_dump(b, "uplink", &up))
		return false;
	if (!telemetry_page_dump(b, "downlink", &down))
		return false;
	if (!telemetry_page_dump(b, "requests", &requests))
		return false;
	blobmsg_close_table(b, t);
	return true;
}

bool usteer_telemetry_dump_query(struct blob_buf *b, uint64_t now,
	const struct usteer_telemetry_query *query)
{
	uint32_t requested = query->limit;
	if (!requested || requested > USTEER_TELEMETRY_MAX_LIMIT)
		requested = USTEER_TELEMETRY_DEFAULT_LIMIT;
	return telemetry_dump_page(b, now, query, requested);
}

/* Retry only on a proven application-budget failure, not on OOM or any
 * other serialization error. Halving gives at most six attempts (32..1).
 * Reinitialize the same buffer, including after a failed nested open,
 * rather than sending an incomplete reply or allocating a second buffer.
 * No ubus invocation/event dispatch occurs between these attempts. */
bool usteer_telemetry_build_response(struct usteer_telemetry_response *r,
	uint64_t now, const struct usteer_telemetry_query *query)
{
	struct usteer_telemetry_query q = *query;
	uint32_t requested;
	if (!q.limit || q.limit > USTEER_TELEMETRY_MAX_LIMIT)
		return false;
	requested = q.limit;
	r->buf.grow = telemetry_response_grow;
	for (;;) {
		r->budget_exceeded = false;
		if (blob_buf_init(&r->buf, 0))
			return false;
		if (telemetry_dump_page(&r->buf, now, &q, requested))
			return blob_raw_len(r->buf.head) <= USTEER_TELEMETRY_MAX_BYTES;
		if (!r->budget_exceeded || q.limit == 1)
			return false;
		q.limit /= 2;
	}
}

bool usteer_telemetry_dump(struct blob_buf *b, uint64_t now)
{
	const struct usteer_telemetry_query q = { .limit = USTEER_TELEMETRY_DEFAULT_LIMIT };
	return usteer_telemetry_dump_query(b, now, &q);
}

#undef TELEMETRY_ADD

void
usteer_measurement_report_del(struct usteer_measurement_report *mr)
{
#ifdef USTEER_OBSERVER_LAB
	obs_daemon_downlink_forget(mr);
#endif
	usteer_timeout_cancel(&tq, &mr->timeout);
	list_del(&mr->node_list);
	list_del(&mr->sta_list);
	list_del(&mr->list);
	free(mr);
}

static void
usteer_measurement_timeout(struct usteer_timeout_queue *q, struct usteer_timeout *t)
{
	struct usteer_measurement_report *mr = container_of(t, struct usteer_measurement_report, timeout);

	usteer_measurement_report_del(mr);
}

static void __usteer_init usteer_measurement_init(void)
{
	usteer_timeout_init(&tq);
	tq.cb = usteer_measurement_timeout;
}
