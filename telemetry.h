/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_TELEMETRY_H
#define USTEER_TELEMETRY_H
#include <stdbool.h>
#include <stdint.h>

enum usteer_measurement_source {
	MEAS_SOURCE_BEACON, MEAS_SOURCE_LINK, MEAS_SOURCE_COUNT
};
struct usteer_telemetry_sample {
	uint64_t received_ms;
	int freq;
	uint8_t receiver_bssid[6];
	uint8_t target_bssid[6];
	uint8_t rcpi, rsni;
	bool present;
};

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
