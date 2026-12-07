/* SPDX-License-Identifier: GPL-2.0-only */
#include "../usteer.h"
#include "../node.h"
#include <assert.h>
#include <libubox/avl-cmp.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <libubox/blobmsg_json.h>

struct usteer_config config;
struct avl_tree local_nodes;
uint64_t current_time = 1000000;

static unsigned int realloc_calls, fail_realloc_at;
void *__real_realloc(void *p, size_t n);
void *__wrap_realloc(void *p, size_t n)
{
	realloc_calls++;
	if (fail_realloc_at && realloc_calls == fail_realloc_at)
		return NULL;
	return __real_realloc(p, n);
}
static bool (*saved_grow)(struct blob_buf *, int);
static unsigned int grow_calls, fail_at;
static bool fault_grow(struct blob_buf *b, int extra)
{
	if (++grow_calls == fail_at)
		return false;
	return saved_grow(b, extra);
}

static void test_serialization_faults(void)
{
	const struct usteer_telemetry_query q = { .limit = 16 };
	unsigned int failures = 0, n;
	for (n = 1; n <= 32; n++) {
		struct blob_buf b = {};
		assert(usteer_telemetry_buffer_init(&b));
		saved_grow = b.grow;
		b.grow = fault_grow;
		grow_calls = 0;
		fail_at = n;
		bool ok = usteer_telemetry_dump_query(&b, current_time + 30203, &q);
		if (ok) {
			assert(grow_calls < n);
			assert(blob_raw_len(b.head) <= USTEER_TELEMETRY_MAX_BYTES);
			blob_buf_free(&b);
			break;
		}
		assert(grow_calls == n);
		failures++;
		blob_buf_free(&b); /* head may be nested; never send a partial reply */
	}
	assert(failures && n <= 32);
	printf("PASS: serializer grow failures safely rejected (%u fault points)\n", failures);
}

static void test_adaptive_response(void)
{
	static const struct blobmsg_policy policy[] = {
		{ "pagination", BLOBMSG_TYPE_TABLE },
	};
	static const struct blobmsg_policy pages[] = {
		{ "limit_per_array", BLOBMSG_TYPE_INT32 },
		{ "requested_limit_per_array", BLOBMSG_TYPE_INT32 },
		{ "budget_limited", BLOBMSG_TYPE_INT8 },
		{ "uplink", BLOBMSG_TYPE_TABLE },
		{ "downlink", BLOBMSG_TYPE_TABLE },
		{ "requests", BLOBMSG_TYPE_TABLE },
	};
	static const struct blobmsg_policy page[] = {
		{ "offset", BLOBMSG_TYPE_INT32 },
		{ "returned", BLOBMSG_TYPE_INT32 },
		{ "has_more", BLOBMSG_TYPE_INT8 },
		{ "next_offset", BLOBMSG_TYPE_INT64 },
	};
	const uint32_t limits[] = { 1, 8, 16, 24, 32 };
	struct usteer_telemetry_query q = {};
	unsigned int i, j, n, failures = 0;
	for (i = 0; i < ARRAY_SIZE(limits); i++) {
		struct usteer_telemetry_response r = {};
		struct blob_attr *tb[1], *p[6], *row[4];
		uint32_t effective;
		q.limit = limits[i];
		assert(usteer_telemetry_build_response(&r, current_time, &q));
		assert(blob_raw_len(r.buf.head) <= USTEER_TELEMETRY_MAX_BYTES);
		assert(!blobmsg_parse(policy, 1, tb, blob_data(r.buf.head), blob_len(r.buf.head)));
		assert(tb[0] && !blobmsg_parse_attr(pages, ARRAY_SIZE(pages), p, tb[0]));
		for (j = 0; j < ARRAY_SIZE(pages); j++) assert(p[j]);
		effective = blobmsg_get_u32(p[0]);
		assert(effective >= 1 && effective <= q.limit);
		assert(blobmsg_get_u32(p[1]) == q.limit);
		assert(blobmsg_get_bool(p[2]) == (effective < q.limit));
		if (q.limit == 32) assert(effective < 32);
		for (j = 3; j < 6; j++) {
			assert(!blobmsg_parse_attr(page, ARRAY_SIZE(page), row, p[j]));
			for (n = 0; n < ARRAY_SIZE(page); n++) assert(row[n]);
			assert(blobmsg_get_u32(row[0]) == 0);
			assert(blobmsg_get_u32(row[1]) == effective);
			assert(blobmsg_get_bool(row[2]));
			assert(blobmsg_get_u64(row[3]) == effective);
		}
		printf("ADAPT requested=%u effective=%u bytes=%zu\n", q.limit, effective, blob_raw_len(r.buf.head));
		blob_buf_free(&r.buf);
	}
	/* Every actual realloc failure is terminal, never a smaller success. */
	q.limit = 32;
	for (n = 1; n <= 16; n++) {
		struct usteer_telemetry_response r = {};
		realloc_calls = 0; fail_realloc_at = n;
		bool ok = usteer_telemetry_build_response(&r, current_time, &q);
		fail_realloc_at = 0;
		if (ok) {
			assert(realloc_calls < n);
			blob_buf_free(&r.buf);
			break;
		}
		assert(realloc_calls == n && !r.budget_exceeded);
		failures++;
		blob_buf_free(&r.buf);
	}
	assert(failures >= 2 && n <= 16);
	printf("PASS: A02 adaptive pages and terminal OOM (%u realloc fault points)\n", failures);
}

static void benchmark_serialization(void)
{
	enum { N = 128, ITER = 200 };
	struct sta *stations = calloc(N, sizeof(*stations));
	struct sta_info *entries = calloc(N, sizeof(*entries));
	struct usteer_node node = {};
	struct usteer_report_metadata beacon = {}, link = {};
	struct usteer_telemetry_query q = { .limit = 16 };
	struct blob_buf b = {};
	unsigned int i, max_bytes = 0;
	clock_t begin;
	assert(stations && entries);
	avl_init(&local_nodes, avl_strcmp, false, NULL);
	node.avl.key = "hostapd.benchmark";
	node.bssid[5] = 0xdd; node.freq = 5745;
	strcpy(node.ssid, "lab");
	INIT_LIST_HEAD(&node.measurements);
	INIT_LIST_HEAD(&node.sta_info);
	avl_insert(&local_nodes, &node.avl);
	beacon.present = (1U << REPORT_OP_CLASS) | (1U << REPORT_CHANNEL) |
		(1U << REPORT_START_TIME) | (1U << REPORT_DURATION) | (1U << REPORT_MODE);
	beacon.value[REPORT_OP_CLASS] = 124; beacon.value[REPORT_CHANNEL] = 149;
	beacon.value[REPORT_DURATION] = 50;
	link.present = 1U << REPORT_DIALOG_TOKEN;
	link.value[REPORT_DIALOG_TOKEN] = 1;
	for (i = 0; i < N; i++) {
		struct sta *s = &stations[i];
		struct sta_info *si = &entries[i];
		s->addr[0] = 2; s->addr[5] = i;
		INIT_LIST_HEAD(&s->measurements); INIT_LIST_HEAD(&s->nodes);
		si->sta = s; si->node = &node; si->connected = STA_CONNECTED;
		si->signal = -55; si->association_epoch = 1;
		list_add(&si->list, &s->nodes); list_add(&si->node_list, &node.sta_info);
		beacon.value[REPORT_START_TIME] = i + 1;
		assert(usteer_telemetry_add(s, &node, &node, MEAS_SOURCE_BEACON, 138, 0, current_time, &beacon));
		assert(usteer_telemetry_add(s, &node, &node, MEAS_SOURCE_LINK, 148, 60, current_time, &link));
		usteer_request_finish(usteer_request_begin(MEAS_SOURCE_BEACON, s->addr, node.bssid,
			"lab", 1, 124, 149, 50, current_time), 0);
	}
	begin = clock();
	for (i = 0; i < ITER; i++) {
		b = (struct blob_buf){};
		assert(usteer_telemetry_buffer_init(&b));
		q.uplink_offset = (i % 8) * 16;
		q.downlink_offset = (i % 16) * 16;
		q.request_offset = (i % 8) * 16;
		assert(usteer_telemetry_dump_query(&b, current_time, &q));
		unsigned int bytes = blob_raw_len(b.head);
		assert(bytes <= USTEER_TELEMETRY_MAX_BYTES);
		if (bytes > max_bytes) max_bytes = bytes;
		blob_buf_free(&b);
	}
	printf("BENCH telemetry native CPU: stations=%u reports=%u queries=%u max_blob_bytes=%u mean_cpu_us=%.2f\n",
		N, 2*N, ITER, max_bytes, (double)(clock()-begin)*1000000.0/CLOCKS_PER_SEC/ITER);
	printf("BENCH struct bytes: measurement_parent=%zu sample=%zu previous_signature=%zu sta_info=%zu request=%zu\n",
		sizeof(struct usteer_measurement_report), sizeof(struct usteer_telemetry_sample),
		sizeof(struct usteer_beacon_signature), sizeof(struct sta_info), sizeof(struct usteer_measurement_request));
	test_adaptive_response();
	/* Filtered query must succeed even at maximum limit. */
	b = (struct blob_buf){};
	q = (struct usteer_telemetry_query){ .limit = 32, .filter_mac = true };
	memcpy(q.mac, stations[0].addr, 6);
	assert(usteer_telemetry_buffer_init(&b));
	assert(usteer_telemetry_dump_query(&b, current_time, &q));
	assert(blob_raw_len(b.head) <= USTEER_TELEMETRY_MAX_BYTES);
	blob_buf_free(&b);
	/* Directly exercise the cap without constructing malformed blob nesting. */
	b = (struct blob_buf){};
	assert(usteer_telemetry_buffer_init(&b));
	assert(!blob_buf_grow(&b, USTEER_TELEMETRY_MAX_BYTES));
	assert((unsigned int)b.buflen <= USTEER_TELEMETRY_MAX_BYTES);
	blob_buf_free(&b);
	usteer_measurement_report_node_cleanup(&node);
	assert(list_empty(&node.measurements));
	for (i = 0; i < N; i++) assert(list_empty(&stations[i].measurements));
	avl_delete(&local_nodes, &node.avl);
	free(entries); free(stations);
	puts("PASS: bounded telemetry stress, memory budget and cleanup");
}

int main(void)
{
	struct sta sta = {};
	struct sta_info si = {}, stale = {}, unknown = {};
	struct usteer_node receiver = {}, target = {};
	struct usteer_measurement_report *mr;
	struct blob_buf b = {}, notification = {};
	struct usteer_report_metadata beacon_meta, link_meta, bad;
	char *json;
	uint64_t id;

	uloop_init();
	avl_init(&local_nodes, avl_strcmp, false, NULL);
	config.local_sta_update = 1000;
	config.measurement_report_timeout = 120000;
	INIT_LIST_HEAD(&sta.measurements);
	INIT_LIST_HEAD(&sta.nodes);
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
	blob_buf_init(&notification, 0);
	blobmsg_add_u16(&notification, "op-class", 124);
	blobmsg_add_u16(&notification, "channel", 149);
	blobmsg_add_u64(&notification, "start-time", 1234567890123ULL);
	blobmsg_add_u16(&notification, "duration", 50);
	blobmsg_add_u16(&notification, "rep-mode", 1);
	blobmsg_add_u16(&notification, "parent-tsf", 65535);
	usteer_telemetry_parse_metadata(MEAS_SOURCE_BEACON, notification.head, &beacon_meta);
	assert(!beacon_meta.malformed && beacon_meta.value[REPORT_START_TIME] == 1234567890123ULL);
	assert(!usteer_report_has(&beacon_meta, REPORT_DIALOG_TOKEN));
	blobmsg_add_u16(&notification, "channel", 149);
	usteer_telemetry_parse_metadata(MEAS_SOURCE_BEACON, notification.head, &bad);
	assert(bad.malformed && !bad.present);
	blob_buf_free(&notification);
	blob_buf_init(&notification, 0);
	blobmsg_add_u16(&notification, "dialog-token", 1);
	blobmsg_add_u16(&notification, "rx-antenna-id", 2);
	blobmsg_add_u16(&notification, "tx-antenna-id", 3);
	usteer_telemetry_parse_metadata(MEAS_SOURCE_LINK, notification.head, &link_meta);
	assert(!link_meta.malformed && link_meta.value[REPORT_DIALOG_TOKEN] == 1);
	blob_buf_free(&notification);
	blob_buf_init(&notification, 0);
	blobmsg_add_u16(&notification, "dialog-token", 256);
	usteer_telemetry_parse_metadata(MEAS_SOURCE_LINK, notification.head, &bad);
	assert(bad.malformed && !bad.present);
	blob_buf_free(&notification);
	blob_buf_init(&notification, 0);
	blobmsg_add_u32(&notification, "dialog-token", 1);
	usteer_telemetry_parse_metadata(MEAS_SOURCE_LINK, notification.head, &bad);
	assert(bad.malformed && !bad.present);
	blob_buf_free(&notification);
	strcpy(target.ssid, "lab");
	/* Both fake station entries exist at notification reception. */
	si.sta = unknown.sta = &sta;
	si.node = &target;
	unknown.node = &receiver;
	si.connected = unknown.connected = STA_CONNECTED;
	list_add(&si.list, &sta.nodes);
	list_add(&unknown.list, &sta.nodes);
	id = usteer_request_begin(MEAS_SOURCE_BEACON, sta.addr, receiver.bssid, "lab",
		1, 124, 0, 50, current_time - 120000);
	usteer_request_finish(id, 0);
	mr = usteer_telemetry_add(&sta, &target, &receiver, MEAS_SOURCE_BEACON, 138, 0, current_time - 119999, &beacon_meta);
	assert(mr && !mr->samples[MEAS_SOURCE_BEACON].possible_repeat);
	assert(usteer_telemetry_add(&sta, &target, &receiver, MEAS_SOURCE_BEACON, 138, 0,
		current_time, &beacon_meta) == mr);
	assert(mr->samples[MEAS_SOURCE_BEACON].possible_repeat);
	assert(mr->samples[MEAS_SOURCE_BEACON].received_ms == current_time - 119999);
	assert(mr->samples[MEAS_SOURCE_BEACON].last_received_ms == current_time);
	assert(mr->samples[MEAS_SOURCE_BEACON].possible_repeat_count == 1);
	assert(mr && mr->samples[MEAS_SOURCE_BEACON].present);
	assert(usteer_measurement_get_rssi(mr) == -117); /* legacy unchanged */
	id = usteer_request_begin(MEAS_SOURCE_LINK, sta.addr, target.bssid, NULL,
		0, 0, 0, 0, current_time - 10);
	usteer_request_finish(id, 0);
	assert(usteer_telemetry_add(&sta, &target, &target, MEAS_SOURCE_LINK, 148, 60, current_time, &link_meta) == mr);
	assert(usteer_measurement_get_rssi(mr) == -36);
	assert(mr->samples[MEAS_SOURCE_BEACON].rcpi == 138);
	assert(mr->samples[MEAS_SOURCE_LINK].rcpi == 148);
	assert(usteer_telemetry_fresh(&mr->samples[MEAS_SOURCE_BEACON], current_time, 120000));
	assert(!usteer_telemetry_fresh(&mr->samples[MEAS_SOURCE_BEACON], current_time + 1, 120000));
	assert(!usteer_telemetry_fresh(&mr->samples[MEAS_SOURCE_LINK], current_time - 1, 120000));
	assert(!usteer_telemetry_add(&sta, &target, &target, MEAS_SOURCE_LINK, 256, 60, current_time, NULL));
	assert(!usteer_telemetry_add(&sta, &target, &target, MEAS_SOURCE_LINK, 148, 256, current_time, NULL));
	assert(mr->rcpi == 148 && mr->rsni == 60);
	INIT_LIST_HEAD(&target.sta_info);
	INIT_LIST_HEAD(&receiver.sta_info);
	avl_insert(&local_nodes, &target.avl);
	avl_insert(&local_nodes, &receiver.avl);
	si.sta = stale.sta = unknown.sta = &sta;
	si.node = stale.node = &target;
	unknown.node = &receiver;
	si.connected = stale.connected = unknown.connected = STA_CONNECTED;
	si.signal = -53;
	stale.signal = -75;
	unknown.signal = -68; /* legacy retained, no new sample */
	usteer_uplink_record(&si.uplink, -53, true, current_time);
	usteer_uplink_record(&stale.uplink, -75, false, current_time - 2999);
	usteer_uplink_record(&unknown.uplink, -68, true, current_time);
	usteer_uplink_clear(&unknown.uplink);
	assert(usteer_uplink_fresh(&stale.uplink, current_time, 3000));
	assert(!usteer_uplink_fresh(&stale.uplink, current_time + 1, 3000));
	assert(!usteer_uplink_fresh(&si.uplink, current_time - 1, 3000));
	assert(!usteer_uplink_fresh(&unknown.uplink, current_time, 3000));
	list_add(&si.node_list, &target.sta_info);
	list_add(&stale.node_list, &target.sta_info);
	list_add(&unknown.node_list, &receiver.sta_info);
	blob_buf_init(&b, 0);
	assert(usteer_telemetry_dump(&b, current_time + 1));
	json = blobmsg_format_json(b.head, true);
	assert(json);
	puts(json);
	free(json);
	blob_buf_free(&b);
	/* Same target AND receiver, new report, good metadata, compatible request.
	 * These are synthetic timestamps, not a physical RF calibration. */
	beacon_meta.value[REPORT_MODE] = 0;
	beacon_meta.value[REPORT_START_TIME]++;
	id = usteer_request_begin(MEAS_SOURCE_BEACON, sta.addr, target.bssid, "lab",
		1, 124, 149, 50, current_time);
	usteer_request_finish(id, 0);
	assert(usteer_telemetry_add(&sta, &target, &target, MEAS_SOURCE_BEACON,
		138, 0, current_time + 2, &beacon_meta) == mr);
	blob_buf_init(&b, 0);
	assert(usteer_telemetry_dump(&b, current_time + 3));
	json = blobmsg_format_json(b.head, true);
	assert(json);
	puts(json);
	free(json);
	blob_buf_free(&b);

	/* Even if the same MAC is connected again, invalidate the old pair. */
	usteer_telemetry_invalidate(&sta, target.bssid);
	blob_buf_init(&b, 0);
	assert(usteer_telemetry_dump(&b, current_time + 3));
	json = blobmsg_format_json(b.head, true);
	assert(json);
	puts(json);
	free(json);
	blob_buf_free(&b);
	/* Old samples stay visible but cannot become valid after A->B->A.
	 * The request ledger also records observed AP context invalidation. */
	uint64_t old_context = target.telemetry_context;
	usteer_telemetry_context_changed(&target);
	target.freq = 5180;
	usteer_telemetry_context_changed(&target);
	target.freq = 5745;
	assert(target.telemetry_context != old_context);
	assert(usteer_request_at(2)->ap_context_invalidated);
	assert(!usteer_uplink_fresh(&si.uplink, current_time, 3000));
	blob_buf_init(&b, 0);
	assert(usteer_telemetry_dump(&b, current_time + 4));
	json = blobmsg_format_json(b.head, true);
	assert(json); puts(json); free(json); blob_buf_free(&b);
	/* Reported frequency is independently interpreted. */
	beacon_meta.value[REPORT_OP_CLASS] = 115;
	beacon_meta.value[REPORT_CHANNEL] = 36;
	assert(usteer_telemetry_add(&sta, &target, &target, MEAS_SOURCE_BEACON,
		138, 0, current_time + 5, &beacon_meta) == mr);
	blob_buf_init(&b, 0);
	assert(usteer_telemetry_dump(&b, current_time + 5));
	json = blobmsg_format_json(b.head, true);
	assert(json); puts(json); free(json); blob_buf_free(&b);
	/* Exact repeat after AP context change cannot resurrect old evidence. */
	uint64_t prior_generation = mr->samples[MEAS_SOURCE_BEACON].target_context;
	usteer_telemetry_context_changed(&target);
	assert(usteer_telemetry_add(&sta, &target, &target, MEAS_SOURCE_BEACON,
		138, 0, current_time + 6, &beacon_meta) == mr);
	assert(mr->samples[MEAS_SOURCE_BEACON].target_context == prior_generation);
	assert(mr->samples[MEAS_SOURCE_BEACON].received_ms == current_time + 5);
	/* A new report while a unique request is pending is recorded separately. */
	beacon_meta.value[REPORT_OP_CLASS] = 124;
	beacon_meta.value[REPORT_CHANNEL] = 149;
	beacon_meta.value[REPORT_START_TIME]++;
	id = usteer_request_begin_target(sta.addr, target.bssid, target.bssid,
		"lab", 1, 124, 149, 50, current_time + 20000);
	assert(id);
	assert(usteer_telemetry_add(&sta, &target, &target, MEAS_SOURCE_BEACON,
		138, 0, current_time + 20001, &beacon_meta) == mr);
	assert(mr->samples[MEAS_SOURCE_BEACON].correlation.pending_request_id == id);
	assert(mr->samples[MEAS_SOURCE_BEACON].correlation.status == CORRELATION_RPC_UNCONFIRMED);
	usteer_request_finish(id, 0);
	assert(usteer_telemetry_add(&sta, &target, &target, MEAS_SOURCE_BEACON,
		138, 0, current_time + 20002, &beacon_meta) == mr);
	assert(usteer_request_at(3)->pending_reports == 1);
	assert(usteer_request_at(3)->compatible_reports == 0);
	blob_buf_init(&b, 0);
	assert(usteer_telemetry_dump(&b, current_time + 20003));
	json = blobmsg_format_json(b.head, true);
	assert(json); puts(json); free(json); blob_buf_free(&b);
	/* Pages count matching present rows, independent offsets, no mutation. */
	struct usteer_telemetry_query q = { .limit = 1 };
	blob_buf_init(&b, 0);
	assert(usteer_telemetry_dump_query(&b, current_time + 20003, &q));
	json = blobmsg_format_json(b.head, true);
	assert(json); puts(json); free(json); blob_buf_free(&b);
	q.uplink_offset = 1; q.downlink_offset = 1; q.request_offset = 3;
	blob_buf_init(&b, 0);
	assert(usteer_telemetry_dump_query(&b, current_time + 20003, &q));
	json = blobmsg_format_json(b.head, true);
	assert(json); puts(json); free(json); blob_buf_free(&b);
	q = (struct usteer_telemetry_query){ .limit = 32, .filter_mac = true, .filter_bssid = true };
	memcpy(q.mac, sta.addr, 6); memcpy(q.bssid, receiver.bssid, 6);
	blob_buf_init(&b, 0);
	assert(usteer_telemetry_dump_query(&b, current_time + 20003, &q));
	json = blobmsg_format_json(b.head, true);
	assert(json); puts(json); free(json); blob_buf_free(&b);
	q.mac[0] ^= 1;
	blob_buf_init(&b, 0);
	assert(usteer_telemetry_dump_query(&b, current_time + 20003, &q));
	json = blobmsg_format_json(b.head, true);
	assert(json); puts(json); free(json); blob_buf_free(&b);
	/* A full ring is bounded even with the default no-argument query. */
	for (unsigned int i = 0; i < USTEER_REQUEST_CAPACITY; i++)
		usteer_request_finish(usteer_request_begin(MEAS_SOURCE_LINK, sta.addr,
			target.bssid, NULL, 0, 0, 0, 0, current_time + 30000 + i), 0);
	blob_buf_init(&b, 0);
	assert(usteer_telemetry_dump(&b, current_time + 30200));
	json = blobmsg_format_json(b.head, true);
	assert(json); puts(json); free(json); blob_buf_free(&b);
	q = (struct usteer_telemetry_query){ .limit = 32, .request_offset = 96,
		.uplink_offset = 100, .downlink_offset = 100 };
	blob_buf_init(&b, 0);
	assert(usteer_telemetry_dump_query(&b, current_time + 30200, &q));
	json = blobmsg_format_json(b.head, true);
	assert(json); puts(json); free(json); blob_buf_free(&b);
	/* A->B->A must not replace B, refresh its age or count a new request
	 * observation. A's previous signature survives an AP generation change. */
	struct usteer_report_metadata a_meta = beacon_meta;
	beacon_meta.value[REPORT_START_TIME]++;
	assert(usteer_telemetry_add(&sta, &target, &target, MEAS_SOURCE_BEACON,
		139, 0, current_time + 30201, &beacon_meta) == mr);
	usteer_telemetry_context_changed(&target);
	assert(usteer_telemetry_add(&sta, &target, &target, MEAS_SOURCE_BEACON,
		138, 0, current_time + 30202, &a_meta) == mr);
	assert(mr->samples[MEAS_SOURCE_BEACON].rcpi == 139);
	assert(mr->samples[MEAS_SOURCE_BEACON].received_ms == current_time + 30201);
	assert(mr->samples[MEAS_SOURCE_BEACON].target_context != target.telemetry_context);
	assert(mr->displaced_repeat_count == 1 && mr->last_displaced_repeat_ms == current_time + 30202);
	assert(mr->rcpi == 138); /* Legacy projection still accepts the notification. */
	blob_buf_init(&b, 0);
	assert(usteer_telemetry_dump(&b, current_time + 30203));
	json = blobmsg_format_json(b.head, true);
	assert(json); puts(json); free(json); blob_buf_free(&b);
	/* A signature older than the two displaced slots is not detectable. */
	beacon_meta.value[REPORT_START_TIME]++;
	assert(usteer_telemetry_add(&sta, &target, &target, MEAS_SOURCE_BEACON,
		140, 0, current_time + 30204, &beacon_meta) == mr);
	beacon_meta.value[REPORT_START_TIME]++;
	assert(usteer_telemetry_add(&sta, &target, &target, MEAS_SOURCE_BEACON,
		141, 0, current_time + 30205, &beacon_meta) == mr);
	assert(usteer_telemetry_add(&sta, &target, &target, MEAS_SOURCE_BEACON,
		138, 0, current_time + 30206, &a_meta) == mr);
	assert(mr->samples[MEAS_SOURCE_BEACON].rcpi == 138);
	assert(mr->displaced_repeat_count == 1);
	test_serialization_faults();
	usteer_measurement_report_node_cleanup(&target);
	assert(list_empty(&sta.measurements) && list_empty(&target.measurements));
	benchmark_serialization();
	uloop_done();
	puts("PASS: actual measurement cache, source separation, octet bounds and freshness");
	return 0;
}
