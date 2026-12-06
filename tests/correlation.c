/* SPDX-License-Identifier: GPL-2.0-only */
#include "../telemetry.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t mac[6] = {1}, ap[6] = {2}, target[6] = {3}, other[6] = {4};
static struct usteer_report_metadata beacon = {
	.present = (1U << REPORT_OP_CLASS) | (1U << REPORT_CHANNEL),
	.value = { [REPORT_OP_CLASS] = 128, [REPORT_CHANNEL] = 149 }
}, link = {
	.present = 1U << REPORT_DIALOG_TOKEN,
	.value = { [REPORT_DIALOG_TOKEN] = 1 }
};
static struct usteer_correlation check(enum usteer_measurement_source source,
	const uint8_t *receiver, const uint8_t *dest, const char *ssid,
	const struct usteer_report_metadata *m, uint64_t now)
{
	return usteer_request_correlate(source, mac, receiver, dest, ssid, m, now);
}
int main(void)
{
	uint64_t id, id2;
	uint32_t i;
	struct usteer_correlation r;
	assert(check(MEAS_SOURCE_LINK, ap, ap, "", &link, 100).status == CORRELATION_NO_HISTORY);
	id = usteer_request_begin(MEAS_SOURCE_LINK, mac, ap, NULL, 0, 0, 0, 0, 100);
	assert(id == 1);
	r = check(MEAS_SOURCE_LINK, ap, ap, "", &link, 100);
	assert(r.status == CORRELATION_RPC_UNCONFIRMED && r.pending_request_id == id);
	usteer_request_observe_pending(id);
	assert(usteer_request_at(0)->pending_reports == 1);
	assert(!strcmp(usteer_request_pending_outcome(id), "pending"));
	usteer_request_finish(id, 0);
	assert(!strcmp(usteer_request_pending_outcome(id), "rpc_succeeded_unverified"));
	usteer_request_observe_pending(id);
	assert(usteer_request_at(0)->pending_reports == 1);
	r = check(MEAS_SOURCE_LINK, ap, ap, "", &link, 5099);
	assert(r.status == CORRELATION_COMPATIBLE && r.request_id == id && r.candidates == 1);
	assert(check(MEAS_SOURCE_LINK, ap, ap, "", &link, 5100).status == CORRELATION_OUTSIDE_WINDOW);
	assert(check(MEAS_SOURCE_LINK, ap, ap, "", &link, 99).status == CORRELATION_OUTSIDE_WINDOW);
	assert(check(MEAS_SOURCE_LINK, other, other, "", &link, 200).status == CORRELATION_NO_HISTORY);
	assert(check(MEAS_SOURCE_LINK, ap, target, "", &link, 200).status == CORRELATION_SCOPE_MISMATCH);
	assert(check(MEAS_SOURCE_LINK, ap, ap, "", NULL, 200).status == CORRELATION_INSUFFICIENT_METADATA);
	link.value[REPORT_DIALOG_TOKEN] = 2;
	assert(check(MEAS_SOURCE_LINK, ap, ap, "", &link, 200).status == CORRELATION_SCOPE_MISMATCH);
	link.value[REPORT_DIALOG_TOKEN] = 1;
	usteer_request_invalidate(mac, ap);
	assert(!strcmp(usteer_request_pending_outcome(id), "association_invalidated"));
	assert(check(MEAS_SOURCE_LINK, ap, ap, "", &link, 200).status == CORRELATION_ASSOCIATION_INVALIDATED);
	id2 = usteer_request_begin(MEAS_SOURCE_LINK, mac, ap, NULL, 0, 0, 0, 0, 200);
	usteer_request_finish(id2, 0);
	assert(check(MEAS_SOURCE_LINK, ap, ap, "", &link, 201).status == CORRELATION_AMBIGUOUS);
	id = usteer_request_begin(MEAS_SOURCE_LINK, mac, ap, NULL, 0, 0, 0, 0, 6000);
	usteer_request_finish(id, 7);
	assert(!strcmp(usteer_request_pending_outcome(id), "rpc_failed"));
	assert(check(MEAS_SOURCE_LINK, ap, ap, "", &link, 6001).status == CORRELATION_RPC_UNCONFIRMED);
	id = usteer_request_begin(MEAS_SOURCE_BEACON, mac, ap, "lab", 1, 128, 149, 50, 7000);
	usteer_request_finish(id, 0);
	r = check(MEAS_SOURCE_BEACON, ap, target, "lab", &beacon, 7001);
	assert(r.status == CORRELATION_COMPATIBLE && r.requested_mode == 1 && r.request_id == id);
	assert(check(MEAS_SOURCE_BEACON, ap, target, "other", &beacon, 7001).status == CORRELATION_SCOPE_MISMATCH);
	beacon.value[REPORT_CHANNEL] = 36;
	assert(check(MEAS_SOURCE_BEACON, ap, target, "lab", &beacon, 7001).status == CORRELATION_SCOPE_MISMATCH);
	beacon.value[REPORT_CHANNEL] = 149;
	beacon.malformed = true;
	assert(check(MEAS_SOURCE_BEACON, ap, target, "lab", &beacon, 7001).status == CORRELATION_INSUFFICIENT_METADATA);
	beacon.malformed = false;
	assert(check(MEAS_SOURCE_BEACON, ap, target, "lab", &beacon, 22000).status == CORRELATION_OUTSIDE_WINDOW);
	for (i = 0; i < USTEER_REQUEST_CAPACITY; i++)
		usteer_request_finish(usteer_request_begin(MEAS_SOURCE_LINK, other, ap, NULL, 0, 0, 0, 0, 8000), 0);
	assert(usteer_request_count() == USTEER_REQUEST_CAPACITY);
	assert(usteer_request_overwritten() == 4);
	assert(usteer_request_evicted_until() == 22000);
	assert(usteer_request_at(0)->id == 5);
	assert(usteer_request_at(127)->id == 132);
	assert(!usteer_request_at(128));
	assert(check(MEAS_SOURCE_BEACON, ap, target, "lab", &beacon, 8001).status == CORRELATION_HISTORY_INCOMPLETE);
	assert(check(MEAS_SOURCE_BEACON, ap, target, "lab", &beacon, 22000).status == CORRELATION_NO_HISTORY);
	/* Completing an overwritten ID cannot update its replacement. */
	usteer_request_finish(1, 99);
	assert(!strcmp(usteer_request_pending_outcome(1), "history_unavailable"));
	assert(usteer_request_at(0)->rpc_status == 0);
	/* Known same-channel global 20 MHz aliases only. */
	beacon.value[REPORT_OP_CLASS] = 125;
	id = usteer_request_begin_target(mac, ap, target, "lab", 1, 124, 149, 30, 90000);
	assert(id);
	usteer_request_finish(id, 0);
	assert(check(MEAS_SOURCE_BEACON, ap, target, "lab", &beacon, 90001).status == CORRELATION_COMPATIBLE);
	beacon.value[REPORT_OP_CLASS] = 128;
	assert(check(MEAS_SOURCE_BEACON, ap, target, "lab", &beacon, 90001).status == CORRELATION_SCOPE_MISMATCH);
	beacon.value[REPORT_OP_CLASS] = 124;
	usteer_request_invalidate_ap(target, "lab");
	assert(check(MEAS_SOURCE_BEACON, ap, target, "lab", &beacon, 90001).status == CORRELATION_AP_CONTEXT_INVALIDATED);
	puts("PASS: primary frequency aliases and AP context invalidation");
	puts("PASS: conservative correlation, overlapping/invalidated/failed requests, scope, clock boundaries and ring eviction");
	return 0;
}
