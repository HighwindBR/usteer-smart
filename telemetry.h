/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_TELEMETRY_H
#define USTEER_TELEMETRY_H
#include <stdbool.h>
#include <stdint.h>

enum usteer_measurement_source {
	MEAS_SOURCE_BEACON, MEAS_SOURCE_LINK, MEAS_SOURCE_COUNT
};
/* Native hostapd ubus notification fields, not inferred request metadata. */
enum usteer_report_field {
	REPORT_OP_CLASS, REPORT_CHANNEL, REPORT_START_TIME, REPORT_DURATION,
	REPORT_INFO, REPORT_ANTENNA, REPORT_PARENT_TSF, REPORT_MODE,
	REPORT_DIALOG_TOKEN, REPORT_RX_ANTENNA, REPORT_TX_ANTENNA,
	REPORT_FIELD_COUNT
};

struct usteer_report_metadata {
	uint64_t value[REPORT_FIELD_COUNT];
	uint32_t present;
	bool malformed;
};

static inline bool usteer_report_has(const struct usteer_report_metadata *m,
				    enum usteer_report_field field)
{
	return !!(m->present & (1U << field));
}

/* Per-array serialization limits; pagination is a best-effort live view. */
#define USTEER_TELEMETRY_DEFAULT_LIMIT 16U
#define USTEER_TELEMETRY_MAX_LIMIT 32U
/* Application budget for the binary blob, excluding ubus envelope/JSON. */
#define USTEER_TELEMETRY_MAX_BYTES (60U * 1024U)
struct usteer_telemetry_query {
	uint32_t limit, uplink_offset, downlink_offset, request_offset;
	bool filter_mac, filter_bssid;
	uint8_t mac[6], bssid[6];
};

#define USTEER_REQUEST_CAPACITY 128
#define USTEER_TARGET_INTERVAL_MS 60000U
#define USTEER_LINK_WINDOW_MS 5000U
#define USTEER_BEACON_WINDOW_MS 15000U

enum usteer_correlation_status {
	CORRELATION_NO_HISTORY, CORRELATION_COMPATIBLE, CORRELATION_AMBIGUOUS,
	CORRELATION_OUTSIDE_WINDOW, CORRELATION_SCOPE_MISMATCH,
	CORRELATION_INSUFFICIENT_METADATA, CORRELATION_RPC_UNCONFIRMED,
	CORRELATION_ASSOCIATION_INVALIDATED, CORRELATION_HISTORY_INCOMPLETE,
	CORRELATION_AP_CONTEXT_INVALIDATED,
	CORRELATION_STATUS_COUNT
};
struct usteer_measurement_request {
	uint64_t id, sent_ms;
	uint8_t mac[6], receiver[6];
	char ssid[33];
	enum usteer_measurement_source source;
	uint32_t mode, op_class, channel, duration;
	int rpc_status;
	bool rpc_complete, invalidated, directed, ap_context_invalidated;
	uint8_t target_bssid[6];
	uint32_t compatible_reports, flagged_reports, pending_reports;
};
struct usteer_correlation {
	enum usteer_correlation_status status;
	uint32_t candidates;
	uint64_t request_id, request_sent_ms, pending_request_id;
	uint32_t requested_mode;
};
uint64_t usteer_request_begin(enum usteer_measurement_source source,
	const uint8_t mac[6], const uint8_t receiver[6], const char *ssid,
	uint32_t mode, uint32_t op_class, uint32_t channel, uint32_t duration, uint64_t now);
uint64_t usteer_request_begin_target(const uint8_t mac[6], const uint8_t receiver[6],
	const uint8_t target[6], const char *ssid, uint32_t mode, uint32_t op_class,
	uint32_t channel, uint32_t duration, uint64_t now);
bool usteer_target_rate_ready(uint64_t now);
bool usteer_target_recent_beacon(const uint8_t mac[6], const uint8_t receiver[6], uint64_t now);
void usteer_request_observe(uint64_t id, bool flagged);
void usteer_request_observe_pending(uint64_t id);
const char *usteer_request_pending_outcome(uint64_t id);
void usteer_request_finish(uint64_t id, int rpc_status);
void usteer_request_invalidate(const uint8_t mac[6], const uint8_t receiver[6]);
void usteer_request_invalidate_ap(const uint8_t bssid[6], const char *ssid);
struct usteer_correlation usteer_request_correlate(enum usteer_measurement_source source,
	const uint8_t mac[6], const uint8_t receiver[6], const uint8_t target[6],
	const char *target_ssid, const struct usteer_report_metadata *metadata, uint64_t now);
const char *usteer_correlation_name(enum usteer_correlation_status status);
uint32_t usteer_request_count(void);
uint64_t usteer_request_overwritten(void);
uint64_t usteer_request_evicted_until(void);
const struct usteer_measurement_request *usteer_request_at(uint32_t index);

struct usteer_telemetry_sample {
	uint64_t received_ms, last_received_ms;
	uint32_t possible_repeat_count;
	uint64_t receiver_context, target_context, association_epoch;
	int freq;
	uint8_t receiver_bssid[6];
	uint8_t target_bssid[6];
	uint8_t rcpi, rsni;
	bool present;
	bool possible_repeat;
	bool receiver_connected_at_receive, association_invalidated;
	int receiver_freq;
	struct usteer_report_metadata metadata;
	struct usteer_correlation correlation;
};

/* Two displaced beacon signatures per existing STA/target. Exact metadata
 * equality is only a possible repeat, not a frame identity. No allocations. */
#define USTEER_BEACON_PREVIOUS_CAPACITY 2U
struct usteer_beacon_signature {
	struct usteer_report_metadata metadata;
	uint8_t receiver_bssid[6], target_bssid[6], rcpi, rsni;
	bool present;
};

/* Quality dimensions, not an additive confidence score. */
enum usteer_quality_flag {
	QUALITY_STALE = 1U << 0,
	QUALITY_CLOCK = 1U << 1,
	QUALITY_RCPI_INVALID = 1U << 2,
	QUALITY_RCPI_CENSORED = 1U << 3,
	QUALITY_RSNI_ZERO = 1U << 4,
	QUALITY_RSNI_UNAVAILABLE = 1U << 5,
	QUALITY_METADATA = 1U << 6,
	QUALITY_REPORT_FLAGS = 1U << 7,
	QUALITY_REPEAT = 1U << 8,
	QUALITY_CORRELATION = 1U << 9,
	QUALITY_ASSOCIATION = 1U << 10,
	QUALITY_TARGET = 1U << 11,
	QUALITY_SOURCE = 1U << 12,
	QUALITY_REPORT_FREQUENCY = 1U << 13,
	QUALITY_RECEIVER_CONTEXT = 1U << 14,
	QUALITY_RSNI_CENSORED = 1U << 15
};
/* Only unambiguous global 20 MHz classes in the initial supported scope.
 * Do not guess primary frequencies from 80/160 MHz center-channel classes
 * or country-specific operating classes. Zero means unresolved. */
static inline int usteer_primary_freq(uint64_t op, uint64_t ch)
{
	if (op == 81 && ch >= 1 && ch <= 13)
		return 2407 + 5 * (int)ch;
	if (op == 82 && ch == 14)
		return 2484;
	if (op == 115 && ch >= 36 && ch <= 48 && ch % 4 == 0)
		return 5000 + 5 * (int)ch;
	if (op == 118 && ch >= 52 && ch <= 64 && ch % 4 == 0)
		return 5000 + 5 * (int)ch;
	if (op == 121 && ch >= 100 && ch <= 140 && ch % 4 == 0)
		return 5000 + 5 * (int)ch;
	if ((op == 124 || op == 125) && ch >= 149 &&
	    ch <= (op == 124 ? 161 : 165) && (ch - 149) % 4 == 0)
		return 5000 + 5 * (int)ch;
	return 0;
}

static inline int usteer_report_primary_freq(const struct usteer_report_metadata *m)
{
	if (!m || m->malformed || !usteer_report_has(m, REPORT_OP_CLASS) ||
	    !usteer_report_has(m, REPORT_CHANNEL))
		return 0;
	return usteer_primary_freq(m->value[REPORT_OP_CLASS], m->value[REPORT_CHANNEL]);
}

#define USTEER_COMPARISON_WINDOW_MS 3000U
struct usteer_calibration_evidence {
	bool comparable;
	uint64_t receive_gap_ms;
	int standard_difference_x2;
	int alternative_difference_x2;
};

uint32_t usteer_quality_flags(const struct usteer_telemetry_sample *s,
	enum usteer_measurement_source source, uint64_t now, uint32_t ttl,
	bool receiver_connected_now, bool target_unchanged);
const char *usteer_quality_status(uint32_t flags);
struct usteer_calibration_evidence usteer_calibration_compare(
	const struct usteer_telemetry_sample *beacon,
	const struct usteer_telemetry_sample *link, uint32_t beacon_flags, uint32_t link_flags);

enum usteer_uplink_source {
	UPLINK_SOURCE_NONE, UPLINK_SOURCE_AP_EVENT, UPLINK_SOURCE_NL80211_AVG
};

struct usteer_uplink_sample {
	uint64_t collected_ms;
	int signal_dbm;
	enum usteer_uplink_source source;
};

/* Call only after the legacy update accepted a real signal. Polling without
 * a signal never refreshes this timestamp. It records collection at the AP,
 * not the driver-internal age of the RF sample or average. */
static inline void usteer_uplink_record(struct usteer_uplink_sample *s,
					int signal, bool avg, uint64_t now)
{
	s->collected_ms = now;
	s->signal_dbm = signal;
	s->source = avg ? UPLINK_SOURCE_NL80211_AVG : UPLINK_SOURCE_AP_EVENT;
}

static inline void usteer_uplink_clear(struct usteer_uplink_sample *s)
{
	*s = (struct usteer_uplink_sample){0};
}

static inline bool usteer_uplink_fresh(const struct usteer_uplink_sample *s,
				      uint64_t now, uint64_t ttl)
{
	return s->source != UPLINK_SOURCE_NONE && now >= s->collected_ms &&
		now - s->collected_ms < ttl;
}

static inline bool usteer_telemetry_octets(uint16_t rcpi, uint16_t rsni)
{
	return rcpi <= 255 && rsni <= 255;
}

/* IEEE 802.11 RCPI: 0 and 220 are censored endpoints, 221-254 reserved,
 * 255 unavailable. The integer is in half-dBm units, not rounded dBm. */
static inline bool usteer_telemetry_rcpi_valid(uint8_t rcpi)
{
	return rcpi <= 220;
}
static inline int usteer_telemetry_rcpi_dbm_x2(uint8_t rcpi)
{
	return (int)rcpi - 220;
}

/* RSNI = 2 * (SINR[dB] + 10); 255 unavailable. 0 is not a vendor ID. */
static inline int usteer_telemetry_rsni_db_x2(uint8_t rsni)
{
	return (int)rsni - 20;
}
static inline bool usteer_telemetry_fresh(const struct usteer_telemetry_sample *s,
					uint64_t now, uint32_t ttl)
{
	return s->present && now >= s->received_ms && now - s->received_ms < ttl;
}
#endif
