/* SPDX-License-Identifier: GPL-2.0-only */
#include "../telemetry.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
	struct usteer_telemetry_sample b = {
		.present = true, .receiver_connected_at_receive = true,
		.rcpi = 172, .rsni = 0, .freq = 2462, .receiver_freq = 2462,
		.received_ms = 10000, .receiver_bssid = {1}, .target_bssid = {1},
		.correlation = { .status = CORRELATION_COMPATIBLE },
		.metadata = {
			.present = (1U << REPORT_OP_CLASS) | (1U << REPORT_CHANNEL) |
				(1U << REPORT_START_TIME) | (1U << REPORT_DURATION) | (1U << REPORT_MODE),
			.value = { [REPORT_OP_CLASS] = 81, [REPORT_CHANNEL] = 11,
				[REPORT_START_TIME] = 123, [REPORT_DURATION] = 50 }
		}
	}, l = b, temp;
	struct usteer_calibration_evidence e;
	uint32_t bf, lf;
	l.rcpi = 170; l.rsni = 60; l.received_ms = 13000;
	l.metadata = (struct usteer_report_metadata){
		.present = 1U << REPORT_DIALOG_TOKEN, .value = { [REPORT_DIALOG_TOKEN] = 1 }
	};
	bf = usteer_quality_flags(&b, MEAS_SOURCE_BEACON, 13000, 120000, true, true);
	lf = usteer_quality_flags(&l, MEAS_SOURCE_LINK, 13000, 120000, true, true);
	assert(bf == QUALITY_RSNI_ZERO && !lf);
	assert(!strcmp(usteer_quality_status(bf), "limited"));
	assert(!strcmp(usteer_quality_status(lf), "reference_candidate"));
	e = usteer_calibration_compare(&b, &l, bf, lf);
	assert(e.comparable && e.receive_gap_ms == 3000);
	assert(e.standard_difference_x2 == 2 && e.alternative_difference_x2 == -116);
	l.received_ms++;
	assert(!usteer_calibration_compare(&b, &l, bf, lf).comparable);
	l.received_ms--;
	l.receiver_bssid[0] = 2;
	assert(!usteer_calibration_compare(&b, &l, bf, lf).comparable);
	l.receiver_bssid[0] = 1;
	l.freq = 5745;
	assert(!usteer_calibration_compare(&b, &l, bf, lf).comparable);
	l.freq = 2462;
	assert(!usteer_calibration_compare(&b, &l, bf | QUALITY_REPEAT, lf).comparable);
	assert(!usteer_calibration_compare(&b, &l, bf, QUALITY_CORRELATION).comparable);
	assert(usteer_quality_flags(&b, MEAS_SOURCE_BEACON, 9999, 120000, true, true) & QUALITY_CLOCK);
	assert(usteer_quality_flags(&b, MEAS_SOURCE_BEACON, 130000, 120000, true, true) & QUALITY_STALE);
	assert(usteer_quality_flags(&b, MEAS_SOURCE_BEACON, 13000, 120000, false, true) & QUALITY_ASSOCIATION);
	assert(usteer_quality_flags(&b, MEAS_SOURCE_BEACON, 13000, 120000, true, false) & QUALITY_TARGET);
	temp = b; temp.rcpi = 255;
	assert(usteer_quality_flags(&temp, MEAS_SOURCE_BEACON, 13000, 120000, true, true) & QUALITY_RCPI_INVALID);
	temp.rcpi = 221;
	assert(!strcmp(usteer_quality_status(usteer_quality_flags(&temp, MEAS_SOURCE_BEACON, 13000, 120000, true, true)), "invalid"));
	temp.rcpi = 0;
	assert(usteer_quality_flags(&temp, MEAS_SOURCE_BEACON, 13000, 120000, true, true) & QUALITY_RCPI_CENSORED);
	temp.rcpi = 220;
	assert(usteer_quality_flags(&temp, MEAS_SOURCE_BEACON, 13000, 120000, true, true) & QUALITY_RCPI_CENSORED);
	temp = l; temp.rsni = 254;
	assert(usteer_quality_flags(&temp, MEAS_SOURCE_LINK, 13000, 120000, true, true) == QUALITY_RSNI_CENSORED);
	assert(!usteer_calibration_compare(&b, &temp, bf, 0).comparable);
	temp = b; temp.rsni = 255;
	assert(usteer_quality_flags(&temp, MEAS_SOURCE_BEACON, 13000, 120000, true, true) & QUALITY_RSNI_UNAVAILABLE);
	temp = b; temp.metadata.malformed = true;
	assert(usteer_quality_flags(&temp, MEAS_SOURCE_BEACON, 13000, 120000, true, true) & QUALITY_METADATA);
	temp = b; temp.metadata.value[REPORT_MODE] = 4;
	assert(usteer_quality_flags(&temp, MEAS_SOURCE_BEACON, 13000, 120000, true, true) & QUALITY_REPORT_FLAGS);
	temp = b; temp.association_invalidated = true;
	assert(usteer_quality_flags(&temp, MEAS_SOURCE_BEACON, 13000, 120000, true, true) & QUALITY_ASSOCIATION);
	temp = b; temp.possible_repeat = true;
	assert(usteer_quality_flags(&temp, MEAS_SOURCE_BEACON, 13000, 120000, true, true) & QUALITY_REPEAT);
	temp = b; temp.correlation.status = CORRELATION_AMBIGUOUS;
	assert(usteer_quality_flags(&temp, MEAS_SOURCE_BEACON, 13000, 120000, true, true) & QUALITY_CORRELATION);
	temp = b; temp.present = false;
	assert(usteer_quality_flags(&temp, MEAS_SOURCE_BEACON, 13000, 120000, true, true) == QUALITY_SOURCE);
	assert(usteer_primary_freq(81, 11) == 2462);
	assert(usteer_primary_freq(124, 149) == 5745 && usteer_primary_freq(125, 149) == 5745);
	assert(!usteer_primary_freq(124, 165) && usteer_primary_freq(125, 165) == 5825);
	assert(!usteer_primary_freq(128, 155) && !usteer_primary_freq(128, 149));
	assert(!usteer_primary_freq(1, 36) && !usteer_primary_freq(81, 255));
	temp = b; temp.metadata.value[REPORT_CHANNEL] = 6;
	assert(usteer_quality_flags(&temp, MEAS_SOURCE_BEACON, 13000, 120000, true, true) & QUALITY_REPORT_FREQUENCY);
	temp = l; temp.association_epoch++;
	assert(!usteer_calibration_compare(&b, &temp, bf, lf).comparable);
	puts("PASS: quality boundaries, uncertainty flags, conservative same-link comparison");
	return 0;
}
