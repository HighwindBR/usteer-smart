/* SPDX-License-Identifier: GPL-2.0-only */
#include "telemetry.h"
#include <string.h>

uint32_t usteer_quality_flags(const struct usteer_telemetry_sample *s,
	enum usteer_measurement_source source, uint64_t now, uint32_t ttl,
	bool receiver_connected_now, bool target_unchanged)
{
	uint32_t flags = 0;
	const struct usteer_report_metadata *m = &s->metadata;

	if (!s->present || (unsigned int)source >= MEAS_SOURCE_COUNT)
		return QUALITY_SOURCE;
	if (now < s->received_ms)
		flags |= QUALITY_CLOCK;
	else if (!usteer_telemetry_fresh(s, now, ttl))
		flags |= QUALITY_STALE;
	if (!usteer_telemetry_rcpi_valid(s->rcpi))
		flags |= QUALITY_RCPI_INVALID;
	else if (s->rcpi == 0 || s->rcpi == 220)
		flags |= QUALITY_RCPI_CENSORED;
	if (s->rsni == 0)
		flags |= QUALITY_RSNI_ZERO;
	else if (s->rsni == 255)
		flags |= QUALITY_RSNI_UNAVAILABLE;
	else if (s->rsni == 254)
		flags |= QUALITY_RSNI_CENSORED;
	if (m->malformed)
		flags |= QUALITY_METADATA;
	if (source == MEAS_SOURCE_BEACON) {
		if (!usteer_report_has(m, REPORT_OP_CLASS) ||
		    !usteer_report_has(m, REPORT_CHANNEL) ||
		    !usteer_report_has(m, REPORT_START_TIME) || !m->value[REPORT_START_TIME] ||
		    !usteer_report_has(m, REPORT_DURATION) ||
		    !usteer_report_has(m, REPORT_MODE))
			flags |= QUALITY_METADATA;
		if (!usteer_report_primary_freq(m) || usteer_report_primary_freq(m) != s->freq)
			flags |= QUALITY_REPORT_FREQUENCY;
		if (usteer_report_has(m, REPORT_MODE) && m->value[REPORT_MODE])
			flags |= QUALITY_REPORT_FLAGS;
	} else if (!usteer_report_has(m, REPORT_DIALOG_TOKEN))
		flags |= QUALITY_METADATA;
	if (s->possible_repeat)
		flags |= QUALITY_REPEAT;
	if (s->correlation.status != CORRELATION_COMPATIBLE)
		flags |= QUALITY_CORRELATION;
	if (!s->receiver_connected_at_receive || !receiver_connected_now ||
	    s->association_invalidated)
		flags |= QUALITY_ASSOCIATION;
	if (!target_unchanged || s->freq <= 0 || s->receiver_freq <= 0)
		flags |= QUALITY_TARGET;
	return flags;
}

const char *usteer_quality_status(uint32_t flags)
{
	if (flags & (QUALITY_RCPI_INVALID | QUALITY_SOURCE))
		return "invalid";
	return flags ? "limited" : "reference_candidate";
}

/* Same link, same receiver and target, near reception times. This is only
 * consistency evidence between uncalibrated reports, not RF ground truth.
 * Do not compare an off-channel beacon against a link report on another AP. */
struct usteer_calibration_evidence usteer_calibration_compare(
	const struct usteer_telemetry_sample *beacon,
	const struct usteer_telemetry_sample *link, uint32_t beacon_flags, uint32_t link_flags)
{
	struct usteer_calibration_evidence e = {0};
	uint64_t gap;

	/* Only ambiguity of RSNI=0 is permitted for the beacon under study. */
	if (!beacon->present || !link->present ||
	    beacon_flags != QUALITY_RSNI_ZERO || link_flags ||
	    beacon->rsni != 0 || !link->rsni || link->rsni >= 254 ||
	    beacon->rcpi == 0 || beacon->rcpi >= 220 ||
	    link->rcpi == 0 || link->rcpi >= 220 ||
	    memcmp(beacon->receiver_bssid, beacon->target_bssid, 6) ||
	    memcmp(link->receiver_bssid, link->target_bssid, 6) ||
	    memcmp(beacon->target_bssid, link->target_bssid, 6) ||
	    beacon->receiver_context != link->receiver_context ||
	    beacon->target_context != link->target_context ||
	    beacon->association_epoch != link->association_epoch ||
	    beacon->freq != link->freq ||
	    beacon->freq != beacon->receiver_freq ||
	    link->freq != link->receiver_freq)
		return e;
	gap = beacon->received_ms >= link->received_ms ?
		beacon->received_ms - link->received_ms : link->received_ms - beacon->received_ms;
	if (gap > USTEER_COMPARISON_WINDOW_MS)
		return e;
	e.comparable = true;
	e.receive_gap_ms = gap;
	e.standard_difference_x2 = usteer_telemetry_rcpi_dbm_x2(beacon->rcpi) -
		usteer_telemetry_rcpi_dbm_x2(link->rcpi);
	e.alternative_difference_x2 = 2 * ((int)beacon->rcpi - 255) -
		usteer_telemetry_rcpi_dbm_x2(link->rcpi);
	return e;
}
