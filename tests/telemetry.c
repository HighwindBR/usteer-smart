/* SPDX-License-Identifier: GPL-2.0-only */
#include "../usteer.h"
#include "../node.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <libubox/blobmsg_json.h>

struct usteer_config config;
struct avl_tree local_nodes;
uint64_t current_time = 1000000;

int main(void)
{
	struct sta sta = {};
	struct usteer_node receiver = {}, target = {};
	struct usteer_measurement_report *mr;
	struct blob_buf b = {};
	char *json;

	uloop_init();
	avl_init(&local_nodes, NULL, false, NULL);
	config.measurement_report_timeout = 120000;
	INIT_LIST_HEAD(&sta.measurements);
	INIT_LIST_HEAD(&receiver.measurements);
	INIT_LIST_HEAD(&target.measurements);
	receiver.avl.key = "hostapd.lab24";
	target.avl.key = "hostapd.lab5";
	receiver.freq = 2462;
	target.freq = 5745;
	receiver.bssid[5] = 0x9a;
	target.bssid[5] = 0x9b;
	assert(usteer_telemetry_rcpi_dbm_x2(172) == -48);
	assert(usteer_telemetry_rcpi_dbm_x2(138) == -82);
	assert(usteer_telemetry_rcpi_dbm_x2(139) == -81);
	assert(usteer_telemetry_rcpi_valid(0) && usteer_telemetry_rcpi_valid(220));
	assert(!usteer_telemetry_rcpi_valid(221) && !usteer_telemetry_rcpi_valid(254) && !usteer_telemetry_rcpi_valid(255));
	assert(usteer_telemetry_rsni_db_x2(0) == -20);
	assert(usteer_telemetry_rsni_db_x2(60) == 40);
	assert(usteer_telemetry_rsni_db_x2(254) == 234);
	mr = usteer_telemetry_add(&sta, &target, &receiver, MEAS_SOURCE_BEACON, 138, 0, current_time - 119999);
	assert(mr && mr->samples[MEAS_SOURCE_BEACON].present);
	assert(usteer_measurement_get_rssi(mr) == -117); /* legacy unchanged */
	assert(usteer_telemetry_add(&sta, &target, &target, MEAS_SOURCE_LINK, 148, 60, current_time) == mr);
	assert(usteer_measurement_get_rssi(mr) == -36);
	assert(mr->samples[MEAS_SOURCE_BEACON].rcpi == 138);
	assert(mr->samples[MEAS_SOURCE_LINK].rcpi == 148);
	assert(usteer_telemetry_fresh(&mr->samples[MEAS_SOURCE_BEACON], current_time, 120000));
	assert(!usteer_telemetry_fresh(&mr->samples[MEAS_SOURCE_BEACON], current_time + 1, 120000));
	assert(!usteer_telemetry_fresh(&mr->samples[MEAS_SOURCE_LINK], current_time - 1, 120000));
	assert(!usteer_telemetry_add(&sta, &target, &target, MEAS_SOURCE_LINK, 256, 60, current_time));
	assert(!usteer_telemetry_add(&sta, &target, &target, MEAS_SOURCE_LINK, 148, 256, current_time));
	assert(mr->rcpi == 148 && mr->rsni == 60);
	blob_buf_init(&b, 0);
	usteer_telemetry_dump(&b, current_time + 1);
	json = blobmsg_format_json(b.head, true);
	assert(json);
	puts(json);
	free(json);
	blob_buf_free(&b);
	usteer_measurement_report_node_cleanup(&target);
	assert(list_empty(&sta.measurements) && list_empty(&target.measurements));
	uloop_done();
	puts("PASS: actual measurement cache, source separation, octet bounds and freshness");
	return 0;
}
