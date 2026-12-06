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

struct usteer_telemetry_sample {
	uint64_t received_ms;
	int freq;
	uint8_t receiver_bssid[6];
	uint8_t target_bssid[6];
	uint8_t rcpi, rsni;
	bool present;
	bool possible_repeat;
	struct usteer_report_metadata metadata;
};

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
