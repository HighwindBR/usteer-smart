/* SPDX-License-Identifier: GPL-2.0-only */
/* Include local_node.c to exercise actual private callback helpers.
 * Link the remaining daemon sources, with main renamed; no live ubus or RF. */
#include "../local_node.c"
#include <assert.h>
#include <stdio.h>

static bool fail_alloc, fail_realloc;
static unsigned int btm_reply_calls;
static uint8_t btm_reply_token;
static unsigned int kick_calls, link_calls, band_calls;
static unsigned int directed_calls, directed_change;
static struct usteer_node *expected_target;
void __wrap_usteer_ubus_kick_client(struct sta_info *si, uint32_t reason)
{
	(void)si; (void)reason;
	kick_calls++;
}
int __wrap_usteer_ubus_trigger_link_measurement(struct sta_info *si)
{
	(void)si;
	link_calls++;
	return 0;
}
int __wrap_usteer_ubus_band_steering_request(struct sta_info *si,
		uint8_t dialog_token, bool disassoc_imminent, uint32_t disassoc_timer,
		bool abridged, uint8_t validity_period)
{
	(void)si; (void)dialog_token; (void)disassoc_imminent;
	(void)disassoc_timer; (void)abridged; (void)validity_period;
	band_calls++;
	return 0;
}
bool __real_usteer_check_request(struct sta_info *si, enum usteer_event_type type);

/* Only intercept final BTM helper call; exercise real receive and dispatch. */
int __wrap_usteer_ubus_bss_transition_request(struct sta_info *si,
		uint8_t dialog_token, bool disassoc_imminent,
		uint32_t disassoc_timer, bool abridged,
		uint8_t validity_period, struct usteer_node *target_node)
{
	assert(si && si->connected == STA_CONNECTED);
	if (target_node) {
		assert(target_node == expected_target && dialog_token == 1);
		assert(abridged && validity_period);
		assert(disassoc_imminent == (si->sta->aggressiveness >= 2));
		assert((disassoc_timer != 0) == (si->sta->aggressiveness >= 3));
		directed_calls++;
		if (directed_change == 1)
			si->sta->aggressiveness = 4;
		else if (directed_change == 2)
			usteer_policy_config_generation += 2;
		else if (directed_change == 3)
			config.roam_scan_snr = config.roam_trigger_snr = 0;
		directed_change = 0;
		return 0;
	}
	assert(!disassoc_imminent && !disassoc_timer && abridged);
	assert(validity_period && !target_node);
	btm_reply_calls++;
	btm_reply_token = dialog_token;
	return 0;
}

/* Intercept only the final radio RPC, keeping the production queue,
 * scheduler, monotonic clock and uloop callbacks in the test. */
static unsigned int beacon_calls, beacon_stop_at;
static int beacon_channels[8], beacon_result;
static uint64_t beacon_times[8];
int __wrap_usteer_ubus_beacon_request(struct sta *sta,
				     struct usteer_beacon_request *request)
{
	(void)sta;
	assert(beacon_calls < ARRAY_SIZE(beacon_channels));
	beacon_channels[beacon_calls] = request->channel;
	usteer_update_time();
	beacon_times[beacon_calls++] = current_time;
	if (beacon_calls == beacon_stop_at)
		uloop_end();
	return beacon_result;
}

static void beacon_watchdog(struct uloop_timeout *t)
{
	(void)t;
	uloop_end();
}

static void beacon_run(unsigned int stop_at, int watchdog_ms)
{
	struct uloop_timeout watchdog = { .cb = beacon_watchdog };
	beacon_stop_at = stop_at;
	assert(!uloop_timeout_set(&watchdog, watchdog_ms));
	uloop_run();
	uloop_timeout_cancel(&watchdog);
}
void *__real_realloc(void *p, size_t n);
void *__wrap_realloc(void *p, size_t n)
{
	if (fail_realloc) {
		fail_realloc = false;
		return NULL;
	}
	return __real_realloc(p, n);
}

static void node_blob_oom_tests(struct usteer_local_node *ln)
{
	struct blob_buf old = {}, newer = {}, data = {};
	struct blob_attr *dest = NULL, *saved, *tb;
	struct kvlist kv;
	static const struct blobmsg_policy value = { "value", BLOBMSG_TYPE_ARRAY };
	void *nest;
	assert(!blob_buf_init(&old, 0));
	assert(!blobmsg_add_string(&old, "old", "value"));
	assert(!blob_buf_init(&newer, 0));
	assert(!blobmsg_add_string(&newer, "new", "a longer value"));
	assert(blob_pad_len(old.head) != blob_pad_len(newer.head));
	fail_realloc = true;
	assert(!usteer_node_set_blob(&dest, old.head) && !dest && !fail_realloc);
	assert(usteer_node_set_blob(&dest, old.head));
	saved = dest;
	fail_realloc = true;
	assert(!usteer_node_set_blob(&dest, newer.head) && !fail_realloc);
	assert(dest == saved && !memcmp(dest, old.head, blob_pad_len(old.head)));
	assert(usteer_node_set_blob(&dest, newer.head));
	assert(!memcmp(dest, newer.head, blob_pad_len(newer.head)));
	assert(usteer_node_set_blob(&dest, dest));
	assert(usteer_node_set_blob(&dest, NULL) && !dest);

	/* Local RRM callback drops old advertisement on allocation failure. */
	assert(usteer_node_set_blob(&ln->node.rrm_nr, old.head));
	assert(!blob_buf_init(&data, 0));
	nest = blobmsg_open_array(&data, "value");
	assert(nest);
	assert(!blobmsg_add_string(&data, NULL, "a longer neighbor report"));
	blobmsg_close_array(&data, nest);
	assert(!blobmsg_parse(&value, 1, &tb, blob_data(data.head), blob_len(data.head)));
	assert(tb && blob_pad_len(tb) != blob_pad_len(ln->node.rrm_nr));
	fail_realloc = true;
	usteer_local_node_rrm_nr_cb(&ln->req, 0, data.head);
	assert(!ln->node.rrm_nr && !fail_realloc);
	usteer_local_node_rrm_nr_cb(&ln->req, 0, data.head);
	assert(ln->node.rrm_nr && !memcmp(ln->node.rrm_nr, tb, blob_pad_len(tb)));
	assert(usteer_node_set_blob(&ln->node.rrm_nr, NULL));

	/* Administrative KV + blob transaction: failing the final realloc
	 * leaves both old representations intact. */
	kvlist_init(&kv, kvlist_blob_len);
	assert(!blob_buf_init(&data, 0));
	nest = blobmsg_open_table(&data, "data"); assert(nest);
	assert(!blobmsg_add_string(&data, "old", "value"));
	blobmsg_close_table(&data, nest);
	static const struct blobmsg_policy table = { "data", BLOBMSG_TYPE_TABLE };
	assert(!blobmsg_parse(&table, 1, &tb, blob_data(data.head), blob_len(data.head)));
	assert(tb && usteer_node_update_data(&dest, &kv, tb, false));
	saved = dest;
	assert(!blob_buf_init(&data, 0));
	nest = blobmsg_open_table(&data, "data"); assert(nest);
	assert(!blobmsg_add_string(&data, "new", "a longer value"));
	blobmsg_close_table(&data, nest);
	assert(!blobmsg_parse(&table, 1, &tb, blob_data(data.head), blob_len(data.head)));
	fail_realloc = true;
	assert(!usteer_node_update_data(&dest, &kv, tb, false) && !fail_realloc);
	assert(dest == saved && kvlist_get(&kv, "old") && !kvlist_get(&kv, "new"));
	assert(usteer_node_update_data(&dest, &kv, tb, false));
	assert(kvlist_get(&kv, "old") && kvlist_get(&kv, "new"));
	assert(!blob_buf_init(&data, 0));
	nest = blobmsg_open_array(&data, "value"); assert(nest);
	assert(!blobmsg_add_string(&data, NULL, "old"));
	assert(!blobmsg_add_string(&data, NULL, "new"));
	blobmsg_close_array(&data, nest);
	assert(!blobmsg_parse(&value, 1, &tb, blob_data(data.head), blob_len(data.head)));
	assert(usteer_node_update_data(&dest, &kv, tb, true));
	assert(!dest && !kvlist_get(&kv, "old") && !kvlist_get(&kv, "new"));
	kvlist_free(&kv);
	blob_buf_free(&old); blob_buf_free(&newer); blob_buf_free(&data);
	puts("PASS: A04 first/existing allocation failure, local RRM invalidation and atomic node data");
}
void *__real_calloc(size_t n, size_t size);
void *__wrap_calloc(size_t n, size_t size)
{
	if (fail_alloc) {
		fail_alloc = false;
		return NULL;
	}
	return __real_calloc(n, size);
}
/* Intercept only side effects of the station event path. All remaining
 * symbols come from the actual daemon, including globals and constructors. */
bool __wrap_usteer_check_request(struct sta_info *si, enum usteer_event_type type)
{
	(void)si; (void)type; return true;
}
void __wrap_usteer_send_sta_update(struct sta_info *si) { (void)si; }

static void caps(struct sta_info *si, int kind)
{
	struct blob_buf msg = {};
	void *table, *a;
	struct blob_attr *attr;
	int rem;
	blob_buf_init(&msg, 0);
	table = blobmsg_open_table(&msg, "station");
	if (kind != 3) {
		a = blobmsg_open_array(&msg, "rrm");
		if (kind == 0)
			blobmsg_add_u32(&msg, "", 0x71);
		if (kind == 2)
			blobmsg_add_u32(&msg, "", 256);
		blobmsg_close_array(&msg, a);
	}
	a = blobmsg_open_array(&msg, "extended_capabilities");
	blobmsg_add_u32(&msg, "", 0);
	blobmsg_add_u32(&msg, "", 0);
	blobmsg_add_u32(&msg, "", kind == 3 ? 8 : 0);
	if (kind == 2)
		blobmsg_add_string(&msg, "", "bad");
	blobmsg_close_array(&msg, a);
	blobmsg_close_table(&msg, table);
	blob_for_each_attr(attr, msg.head, rem) {
		usteer_local_node_update_sta_rrm_wnm(si, attr);
		break;
	}
	blob_buf_free(&msg);
}
/* Deterministic structured mutations, with an exact allocated input extent.
 * The outer blob stays well-formed for dispatcher tests; the inner fields
 * may be truncated, invalid, duplicated or arbitrary. Not exhaustive fuzzing. */
static void mutation_tests(struct usteer_local_node *ln)
{
	static const struct blobmsg_policy policy[] = {
		{ "address", BLOBMSG_TYPE_STRING }, { "freq", BLOBMSG_TYPE_INT32 },
	};
	struct blob_buf seed = {}, message = {};
	struct blob_attr *tb[2];
	uint32_t state = 0x5a6f1234;
	unsigned int i, j, len, used;
	uint8_t *buf;
	blob_buf_init(&seed, 0);
	blobmsg_add_string(&seed, "address", "02:00:00:00:00:01");
	blobmsg_add_u32(&seed, "freq", 2462);
	len = blob_len(seed.head);
	for (i = 0; i < 4096; i++) {
		used = i % 4 == 0 ? i % (len + 1) : len;
		buf = malloc(used ? used : 1);
		assert(buf);
		memcpy(buf, blob_data(seed.head), used);
		for (j = 0; used && j < 1 + i % 4; j++) {
			state ^= state << 13; state ^= state >> 17; state ^= state << 5;
			buf[state % used] ^= (uint8_t)(state >> 8);
		}
		(void)usteer_parse_fields(policy, 2, tb, buf, used);
		/* Use a valid parent header with an exact padded child extent. */
		if (used && used % 4 == 0) {
			blob_buf_init(&message, 0);
			assert(blob_put_raw(&message, buf, used));
			(void)usteer_handle_event(NULL, &ln->ev.obj, NULL,
				i % 3 == 0 ? "probe" : i % 3 == 1 ? "beacon-report" : "link-measurement-report",
				message.head);
			usteer_sta_node_cleanup(&ln->node);
		}
		free(buf);
	}
	blob_buf_free(&message);
	blob_buf_free(&seed);
	puts("PASS: 4096 bounded deterministic malformed-field mutations and notification dispatch");
}
int main(void)
{
	struct usteer_local_node ln = {};
	struct sta_info *si;
	struct sta *sta;
	struct blob_buf msg = {};
	uint8_t mac[6] = {2, 0, 0, 0, 0, 1};
	bool create;
	unsigned int i, count = 0;
	struct usteer_bss_tm_query *q;
	usteer_init_defaults();
	config.local_mode = true;
	config.syslog = false;
	current_time = 1000;
	uloop_init();
	INIT_LIST_HEAD(&ln.node.sta_info);
	INIT_LIST_HEAD(&ln.node.measurements);
	INIT_LIST_HEAD(&ln.bss_tm_queries);
	ln.node.avl.key = "hostapd.test";
	ln.node.freq = 2462;
	config.local_sta_timeout = 0; /* Defensive path even if config validation bypassed. */
	assert(!usteer_handle_sta_event(&ln.node, mac, __EVENT_TYPE_MAX, 2462, -50));
	assert(!usteer_sta_get(mac, false));
	blob_buf_init(&msg, 0);
	blobmsg_add_string(&msg, "address", "02:00:00:00:00:01");
	blobmsg_add_u32(&msg, "freq", 2462);
	assert(usteer_handle_event(NULL, &ln.ev.obj, NULL, "unknown-test-event", msg.head) == 0);
	assert(!usteer_sta_get(mac, false));
	blobmsg_add_string(&msg, "address", "02:00:00:00:00:02");
	assert(usteer_handle_event(NULL, &ln.ev.obj, NULL, "probe", msg.head) == UBUS_STATUS_INVALID_ARGUMENT);
	assert(!usteer_sta_get(mac, false));
	blob_buf_free(&msg);
	fail_alloc = true;
	assert(usteer_handle_sta_event(&ln.node, mac, EVENT_TYPE_PROBE, 2462, -50));
	assert(!usteer_sta_get(mac, false));
	sta = usteer_sta_get(mac, true);
	assert(sta);
	fail_alloc = true;
	assert(!usteer_sta_info_get(sta, &ln.node, &create));
	assert(!usteer_sta_get(mac, false));
	assert(usteer_handle_sta_event(&ln.node, mac, EVENT_TYPE_PROBE, 2462, -50));
	sta = usteer_sta_get(mac, false);
	assert(sta);
	si = usteer_sta_info_get(sta, &ln.node, NULL);
	assert(si && si->stats[EVENT_TYPE_PROBE].requests == 1);
	assert(usteer_timeout_isset(&si->timeout));
	si->connected = STA_CONNECTED;
	usteer_sta_info_update_timeout(si, 0);
	assert(!usteer_timeout_isset(&si->timeout));
	caps(si, 0);
	assert(si->rrm == 0x71 && !si->bss_transition);
	si->bss_transition = true;
	caps(si, 1);
	assert(!si->rrm && !si->bss_transition);
	caps(si, 2);
	assert(!si->rrm && !si->bss_transition);
	caps(si, 3);
	assert(!si->rrm && si->bss_transition);
	{
		uint64_t epoch = si->association_epoch;
		assert(usteer_assoc_unchanged(si, epoch));
		usteer_sta_disconnected(si);
		assert(!usteer_assoc_unchanged(si, epoch));
		si->connected = STA_CONNECTED;
		assert(!usteer_assoc_unchanged(si, epoch)); /* same entry, new association */
		assert(usteer_assoc_unchanged(si, si->association_epoch));
		/* Malformed nested assoc must leave the old station untouched. */
		void *clients, *client;
		struct blob_attr *cl;
		int rem;
		blob_buf_init(&msg, 0);
		clients = blobmsg_open_table(&msg, "clients");
		client = blobmsg_open_table(&msg, "02:00:00:00:00:01");
		blobmsg_add_u8(&msg, "assoc", 1);
		blobmsg_add_u8(&msg, "assoc", 0);
		blobmsg_close_table(&msg, client);
		blobmsg_close_table(&msg, clients);
		blob_for_each_attr(cl, msg.head, rem) {
			usteer_local_node_set_assoc(&ln, cl);
			break;
		}
		assert(si->connected == STA_CONNECTED && si->association_epoch == epoch + 1);
		blob_buf_free(&msg);
		usteer_sta_disconnected(si);
	}
	assert(!si->rrm && !si->bss_transition && usteer_timeout_isset(&si->timeout));

	/* Staging-only lifecycle regression: a delayed Beacon request belongs to
	 * the association that queued it. Seed the real STA queue, then exercise
	 * the real disconnect function. No RF or hostapd RPC is involved. */
	{
		struct usteer_beacon_request *pending = calloc(1, sizeof(*pending));
		assert(pending);
		ln.obj_id = 123;
		pending->obj_id = ln.obj_id;
		pending->channel = 11;
		pending->op_class = 81;
		strcpy(pending->ssid, "lab");
		si->connected = STA_CONNECTED;
		si->rrm = 0x71;
		list_add_tail(&pending->list, &sta->beacon_requests);
		sta->beacon_request_time = current_time + 2000;
		usteer_sta_disconnected(si);
		assert(list_empty(&sta->beacon_requests));
		assert(sta->beacon_request_time == 0);
		puts("PASS: disconnect clears delayed Beacon requests for the source association");
	}

	/* Check isolation across two local BSS records and cleanup when only
	 * one STA-info entry is removed, not the entire station. */
	{
		struct usteer_local_node other = {};
		struct sta_info *other_si;
		struct usteer_beacon_request *first, *second;
		uint64_t scheduled = current_time + 2000;

		other.obj_id = 456;
		other.node.avl.key = "hostapd.other";
		other.node.freq = 5745;
		other.node.bssid[5] = 2;
		INIT_LIST_HEAD(&other.node.sta_info);
		INIT_LIST_HEAD(&other.node.measurements);
		other_si = usteer_sta_info_get(sta, &other.node, &create);
		assert(other_si && create);
		other_si->connected = STA_CONNECTED;
		si->connected = STA_CONNECTED;
		first = calloc(1, sizeof(*first));
		second = calloc(1, sizeof(*second));
		assert(first && second);
		first->obj_id = ln.obj_id;
		second->obj_id = other.obj_id;
		list_add_tail(&first->list, &sta->beacon_requests);
		list_add_tail(&second->list, &sta->beacon_requests);
		sta->beacon_request_time = scheduled;

		usteer_sta_disconnected(si);
		assert(!list_empty(&sta->beacon_requests));
		assert(sta->beacon_requests.next == &second->list);
		assert(sta->beacon_requests.prev == &second->list);
		assert(sta->beacon_request_time == scheduled);
		/* Repeated disconnect must not affect the remaining source. */
		usteer_sta_disconnected(si);
		assert(sta->beacon_requests.next == &second->list);
		assert(sta->beacon_request_time == scheduled);

		usteer_sta_node_cleanup(&other.node);
		assert(usteer_sta_get(mac, false) == sta);
		assert(list_empty(&sta->beacon_requests));
		assert(!sta->beacon_request_time);
		puts("PASS: source-specific Beacon cancellation and node cleanup");
	}

	/* Exercise the actual enqueue path (no hostapd RPC or timer dispatch).
	 * A changed AP generation/capability must not block fresh scans. */
	{
		struct usteer_beacon_request *pending;
		uint64_t old_context;
		ln.node.channel = 11;
		ln.node.op_class = 81;
		strcpy(ln.node.ssid, "lab");
		usteer_telemetry_context_changed(&ln.node);
		assert(!avl_insert(&local_nodes, &ln.node.avl));
		si->connected = STA_CONNECTED;
		usteer_sta_info_update_timeout(si, 0);
		si->rrm = 0x60;
		config.roam_beacon_req_interval = 2000;

		usteer_policy_trigger_client_scan(si);
		assert(!list_empty(&sta->beacon_requests));
		pending = list_first_entry(&sta->beacon_requests,
					   struct usteer_beacon_request, list);
		assert(pending->mode == BEACON_MEASUREMENT_ACTIVE);
		assert(pending->association_epoch == si->association_epoch);
		assert(pending->source_context == ln.node.telemetry_context);
		old_context = pending->source_context;
		usteer_policy_trigger_client_scan(si);
		assert(sta->beacon_requests.next == &pending->list);
		assert(sta->beacon_requests.prev == &pending->list);

		/* Real status callback changes SSID but not hostapd object ID. */
		blob_buf_init(&msg, 0);
		blobmsg_add_string(&msg, "ssid", "lab-new");
		usteer_local_node_status_cb(&ln.req, 0, msg.head);
		blob_buf_free(&msg);
		assert(ln.node.telemetry_context != old_context);
		usteer_policy_trigger_client_scan(si);
		assert(!list_empty(&sta->beacon_requests));
		pending = list_first_entry(&sta->beacon_requests,
					   struct usteer_beacon_request, list);
		assert(pending->source_context == ln.node.telemetry_context);
		assert(!strcmp(pending->ssid, "lab-new"));

		/* Capability loss invalidates the active request; table fallback
		 * may enqueue again without waiting for the obsolete deadline. */
		si->rrm = 0x40;
		usteer_policy_trigger_client_scan(si);
		assert(!list_empty(&sta->beacon_requests));
		pending = list_first_entry(&sta->beacon_requests,
					   struct usteer_beacon_request, list);
		assert(pending->mode == BEACON_MEASUREMENT_TABLE);

		/* Model a changed observed association generation without eager
		 * cancellation, verifying the independent pruning guard. */
		si->association_epoch++;
		usteer_policy_trigger_client_scan(si);
		assert(!list_empty(&sta->beacon_requests));
		pending = list_first_entry(&sta->beacon_requests,
					   struct usteer_beacon_request, list);
		assert(pending->association_epoch == si->association_epoch);
		si->rrm = 0;
		usteer_policy_trigger_client_scan(si);
		assert(list_empty(&sta->beacon_requests));
		assert(!sta->beacon_request_time);
		avl_delete(&local_nodes, &ln.node.avl);
		usteer_sta_disconnected(si);
		puts("PASS: Beacon enqueue context, SSID, epoch and capability revalidation");
	}

	/* Real timer callback and actual enqueue: two unique channel tuples,
	 * a duplicate AP, and an incomplete target excluded from the queue. */
	{
		struct usteer_local_node target = {}, duplicate = {}, unknown = {};
		struct usteer_beacon_request *pending;
		unsigned int queued = 0;
		uint64_t first_due;

		ln.node.channel = 11;
		ln.node.op_class = 81;
		strcpy(ln.node.ssid, "lab");
		usteer_telemetry_context_changed(&ln.node);
		target.node.avl.key = "hostapd.target";
		target.node.channel = 36;
		target.node.op_class = 115;
		strcpy(target.node.ssid, "lab");
		duplicate.node.avl.key = "hostapd.duplicate";
		duplicate.node.channel = 36;
		duplicate.node.op_class = 115;
		strcpy(duplicate.node.ssid, "lab");
		unknown.node.avl.key = "hostapd.unknown";
		strcpy(unknown.node.ssid, "lab");
		assert(!avl_insert(&local_nodes, &ln.node.avl));
		assert(!avl_insert(&local_nodes, &target.node.avl));
		assert(!avl_insert(&local_nodes, &duplicate.node.avl));
		assert(!avl_insert(&local_nodes, &unknown.node.avl));
		si->connected = STA_CONNECTED;
		usteer_sta_info_update_timeout(si, 0);
		si->rrm = 0x20;
		config.roam_beacon_req_interval = 40;

		usteer_policy_trigger_client_scan(si);
		list_for_each_entry(pending, &sta->beacon_requests, list)
			queued++;
		assert(queued == 2);
		beacon_calls = 0;
		beacon_result = UBUS_STATUS_TIMEOUT;
		beacon_run(1, 1000);
		assert(beacon_calls == 1);
		assert(!list_empty(&sta->beacon_requests));
		first_due = sta->beacon_request_time;
		assert(first_due >= beacon_times[0] + 40);
		beacon_result = 0;
		beacon_run(2, 1000);
		assert(beacon_calls == 2);
		assert(beacon_times[1] >= first_due);
		assert(beacon_channels[0] != beacon_channels[1]);
		assert(list_empty(&sta->beacon_requests));
		assert(!sta->beacon_request_time);

		/* Remove one of two APs advertising the same tuple; it survives. */
		usteer_policy_trigger_client_scan(si);
		avl_delete(&local_nodes, &duplicate.node.avl);
		beacon_calls = 0;
		beacon_run(2, 1000);
		assert(beacon_calls == 2 && list_empty(&sta->beacon_requests));

		/* A target channel change after enqueue must not send the old
		 * tuple, even with the source context still valid. */
		usteer_policy_trigger_client_scan(si);
		target.node.channel = 44;
		beacon_calls = 0;
		beacon_run(2, 160);
		assert(beacon_calls == 1 && beacon_channels[0] == 11);
		assert(list_empty(&sta->beacon_requests));

		/* Fresh scan discovers the new tuple; invalid source epoch
		 * before the timer fires must suppress every outgoing RPC. */
		usteer_policy_trigger_client_scan(si);
		queued = 0;
		list_for_each_entry(pending, &sta->beacon_requests, list) {
			assert(pending->channel == 11 || pending->channel == 44);
			queued++;
		}
		assert(queued == 2);
		si->association_epoch++;
		beacon_calls = 0;
		beacon_run(1, 160);
		assert(!beacon_calls && list_empty(&sta->beacon_requests));
		assert(!sta->beacon_request_time);

		/* Model the accepted config callback's disable/re-enable
		 * invalidation before the original timer gets a turn. */
		usteer_policy_trigger_client_scan(si);
		assert(!list_empty(&sta->beacon_requests));
		usteer_policy_invalidate_beacon_requests();
		beacon_calls = 0;
		beacon_run(1, 160);
		assert(!beacon_calls && list_empty(&sta->beacon_requests));
		usteer_policy_trigger_client_scan(si);
		beacon_run(2, 1000);
		assert(beacon_calls == 2 && list_empty(&sta->beacon_requests));
		puts("PASS: Beacon config invalidation prevents stale work resurrection");

		avl_delete(&local_nodes, &unknown.node.avl);
		avl_delete(&local_nodes, &target.node.avl);
		avl_delete(&local_nodes, &ln.node.avl);
		usteer_sta_disconnected(si);
		puts("PASS: real Beacon timer pacing, failed RPC progress, channel deduplication and stale dispatch rejection");
	}





	blob_buf_init(&msg, 0);
	blobmsg_add_string(&msg, "address", "invalid");
	blobmsg_add_u8(&msg, "dialog-token", 1);
	assert(!usteer_handle_bss_tm_query(&ln, msg.head));
	for (i = 0; i < USTEER_BTM_QUERY_LIMIT + 4; i++) {
		blob_buf_init(&msg, 0);
		blobmsg_add_string(&msg, "address", "02:00:00:00:00:01");
		blobmsg_add_u8(&msg, "dialog-token", i);
		assert(usteer_handle_bss_tm_query(&ln, msg.head) == (i < USTEER_BTM_QUERY_LIMIT));
	}
	list_for_each_entry(q, &ln.bss_tm_queries, list) count++;
	assert(count == USTEER_BTM_QUERY_LIMIT);
	usteer_local_node_pending_bss_tm_free(&ln);
	assert(list_empty(&ln.bss_tm_queries));
	uloop_timeout_cancel(&ln.bss_tm_queries_timeout);
	blob_buf_init(&msg, 0);
	blobmsg_add_string(&msg, "address", "02:00:00:00:00:01");
	blobmsg_add_string(&msg, "address", "02:00:00:00:00:02");
	blobmsg_add_u8(&msg, "dialog-token", 1);
	assert(!usteer_handle_bss_tm_query(&ln, msg.head));
	assert(list_empty(&ln.bss_tm_queries));
	blob_buf_free(&msg);

	/* Strict observation-profile contract: a queued client-initiated BTM
	 * reply must not transmit after switching to passive settings.
	 * Positive control demonstrates the ordinary solicited reply path. */
	{
		struct usteer_config saved = config;
		uint32_t saved_aggression = sta->aggressiveness;
		ln.bss_tm_queries_timeout.cb = usteer_local_node_process_bss_tm_queries;
		si->connected = STA_CONNECTED;
		si->bss_transition = true;
		usteer_sta_info_update_timeout(si, 0);
		config.aggressiveness = sta->aggressiveness = 0;
		config.suppress_btm_query_replies = false;
		btm_reply_calls = 0;
		blob_buf_init(&msg, 0);
		blobmsg_add_string(&msg, "address", "02:00:00:00:00:01");
		blobmsg_add_u8(&msg, "dialog-token", 91);
		assert(usteer_handle_bss_tm_query(&ln, msg.head));
		uloop_timeout_cancel(&ln.bss_tm_queries_timeout);
		usteer_local_node_process_bss_tm_queries(&ln.bss_tm_queries_timeout);
		assert(btm_reply_calls == 1 && btm_reply_token == 91);
		assert(list_empty(&ln.bss_tm_queries));

		blob_buf_init(&msg, 0);
		blobmsg_add_string(&msg, "address", "02:00:00:00:00:01");
		blobmsg_add_u8(&msg, "dialog-token", 92);
		assert(usteer_handle_bss_tm_query(&ln, msg.head));
		config.aggressiveness = sta->aggressiveness = 0;
		config.aggressiveness_mac_list = NULL;
		config.probe_steering = config.assoc_steering = false;
		config.band_steering_interval = 0;
		config.min_snr = 0;
		config.load_kick_enabled = false;
		config.roam_scan_snr = config.roam_trigger_snr = 0;
		config.link_measurement_interval = 0;
		config.target_measurement_enabled = false;
		config.local_mode = true;
		config.suppress_btm_query_replies = true;
		uloop_timeout_cancel(&ln.bss_tm_queries_timeout);
		usteer_local_node_process_bss_tm_queries(&ln.bss_tm_queries_timeout);
		puts("PASS: normal solicited BTM reply positive control");
		fflush(stdout);
		assert(btm_reply_calls == 1);
		assert(list_empty(&ln.bss_tm_queries));

		/* Fresh query in passive settings must also produce no reply. */
		blob_buf_init(&msg, 0);
		blobmsg_add_string(&msg, "address", "02:00:00:00:00:01");
		blobmsg_add_u8(&msg, "dialog-token", 93);
		assert(!usteer_handle_bss_tm_query(&ln, msg.head));
		assert(!ln.bss_tm_queries_timeout.pending);
		uloop_timeout_cancel(&ln.bss_tm_queries_timeout);
		usteer_local_node_process_bss_tm_queries(&ln.bss_tm_queries_timeout);
		assert(btm_reply_calls == 1 && list_empty(&ln.bss_tm_queries));
		/* Explicit opt-out restores ordinary solicited behavior even at
		 * aggressiveness zero; suppression is not implicit in that level. */
		config.suppress_btm_query_replies = false;
		assert(usteer_handle_bss_tm_query(&ln, msg.head));
		uloop_timeout_cancel(&ln.bss_tm_queries_timeout);
		usteer_local_node_process_bss_tm_queries(&ln.bss_tm_queries_timeout);
		assert(btm_reply_calls == 2 && btm_reply_token == 93);
		assert(list_empty(&ln.bss_tm_queries));

		/* Accepted suppression followed by opt-out before dispatch:
		 * old generation must stay invalid. A fresh same-token query
		 * must not be deduplicated against the stale entry. */
		assert(usteer_handle_bss_tm_query(&ln, msg.head));
		config.suppress_btm_query_replies = true;
		usteer_local_node_invalidate_btm_queries();
		config.suppress_btm_query_replies = false;
		assert(usteer_handle_bss_tm_query(&ln, msg.head));
		uloop_timeout_cancel(&ln.bss_tm_queries_timeout);
		usteer_local_node_process_bss_tm_queries(&ln.bss_tm_queries_timeout);
		assert(btm_reply_calls == 3 && btm_reply_token == 93);
		assert(list_empty(&ln.bss_tm_queries));
		/* No replacement query: toggling off cannot revive old work. */
		assert(usteer_handle_bss_tm_query(&ln, msg.head));
		config.suppress_btm_query_replies = true;
		usteer_local_node_invalidate_btm_queries();
		config.suppress_btm_query_replies = false;
		uloop_timeout_cancel(&ln.bss_tm_queries_timeout);
		usteer_local_node_process_bss_tm_queries(&ln.bss_tm_queries_timeout);
		assert(btm_reply_calls == 3 && list_empty(&ln.bss_tm_queries));
		puts("PASS: BTM config generation prevents stale work resurrection");
		blob_buf_free(&msg);
		config = saved;
		sta->aggressiveness = saved_aggression;
		usteer_sta_disconnected(si);
		puts("PASS: strict observation profile suppresses queued and fresh BTM replies");
	}

	/* Real effective-aggression reload and policy cycle; only final action
	 * helpers intercepted. No live ubus or RF. */
	{
		struct usteer_config saved = config;
		struct blob_buf overrides = {};
		static const struct blobmsg_policy array = {
			.name = "overrides", .type = BLOBMSG_TYPE_ARRAY,
		};
		struct blob_attr *values = NULL;
		void *a;
		uint64_t request_id = 123;

		config.aggressiveness_mac_list = NULL;
		config.aggressiveness = 0;
		config.probe_steering = config.assoc_steering = false;
		config.min_snr = 0;
		config.load_kick_enabled = false;
		config.roam_scan_snr = config.roam_trigger_snr = 0;
		config.band_steering_interval = config.link_measurement_interval = 0;
		config.target_measurement_enabled = false;
		config.local_mode = config.suppress_btm_query_replies = true;
		config.local_sta_update = 1000;
		si->connected = STA_CONNECTED;
		si->signal = -85;
		si->rrm = 0x71;
		si->bss_transition = true;
		si->below_min_snr = 100;
		usteer_sta_info_update_timeout(si, 0);
		usteer_sta_load_each_aggressiveness();
		assert(!sta->aggressiveness);
		assert(__real_usteer_check_request(si, EVENT_TYPE_PROBE));
		assert(__real_usteer_check_request(si, EVENT_TYPE_ASSOC));
		assert(__real_usteer_check_request(si, EVENT_TYPE_AUTH));
		kick_calls = link_calls = band_calls = beacon_calls = btm_reply_calls = 0;
		usteer_local_node_kick(&ln);
		usteer_band_steering_perform_steer(&ln);
		usteer_local_node_request_link_measurement(&ln);
		assert(usteer_ubus_target_measurement(si, &ln.node, &request_id) ==
		       UBUS_STATUS_PERMISSION_DENIED && !request_id);
		assert(!kick_calls && !link_calls && !band_calls &&
		       !beacon_calls && !btm_reply_calls);
		puts("PASS: passive profile request and periodic action matrix");

		/* Per-MAC override takes precedence over global zero. Clear it
		 * using the real setter, then re-enable before any policy cycle. */
		assert(!blob_buf_init(&overrides, 0));
		a = blobmsg_open_array(&overrides, "overrides");
		assert(a);
		assert(!blobmsg_add_string(&overrides, NULL, "02:00:00:00:00:01,4"));
		blobmsg_close_array(&overrides, a);
		assert(!blobmsg_parse(&array, 1, &values, blob_data(overrides.head),
				      blob_len(overrides.head)) && values);
		config_set_aggressiveness_mac_list(values);
		usteer_sta_load_each_aggressiveness();
		assert(sta->aggressiveness == 4);
		usteer_update_time();
		config.band_steering_interval = 1000;
		si->kick_time = current_time;
		si->kick_origin = USTEER_KICK_BAND;
		config_set_aggressiveness_mac_list(NULL);
		usteer_sta_load_each_aggressiveness();
		assert(!sta->aggressiveness);
		config.aggressiveness = 4;
		usteer_sta_load_each_aggressiveness();
		assert(sta->aggressiveness == 4);
		usteer_local_node_kick(&ln);
		fflush(stdout);
		assert(!kick_calls && !si->kick_time);
		puts("PASS: pending kick cannot resurrect across effective aggression changes");

		/* Preserve a legitimately scheduled kick if effective level
		 * remains four, including when an override masks a global change. */
		si->kick_time = current_time + 10000;
		si->kick_origin = USTEER_KICK_BAND;
		uint64_t scheduled = si->kick_time;
		usteer_sta_load_each_aggressiveness();
		assert(si->kick_time == scheduled);
		config_set_aggressiveness_mac_list(values);
		config.aggressiveness = 3;
		usteer_sta_load_each_aggressiveness();
		assert(sta->aggressiveness == 4 && si->kick_time == scheduled);
		config_set_aggressiveness_mac_list(NULL);
		usteer_sta_load_each_aggressiveness();
		assert(sta->aggressiveness == 3 && !si->kick_time);
		config.aggressiveness = 4;
		usteer_sta_load_each_aggressiveness();
		assert(!si->kick_time);
		/* Positive control: a fresh eligible kick is still dispatched. */
		si->kick_time = current_time;
		si->kick_origin = USTEER_KICK_BAND;
		usteer_local_node_kick(&ln);
		assert(kick_calls == 1);
		usteer_pending_kick_cancel(si);
		config.band_steering_interval = 0;
		puts("PASS: kick cancellation respects effective level and preserves fresh active policy");

		/* Directed roaming reaches actual policy state machine with a
		 * synthetic eligible candidate; final hostapd helper intercepted. */
		struct usteer_node target = { .freq = 5745, .noise = -95 };
		struct sta_info candidate = { .sta = sta, .node = &target, .signal = -50 };
		target.avl.key = "hostapd.directed-lab";
		strcpy(target.ssid, ln.node.ssid);
		target.rrm_nr = overrides.head; /* non-NULL; mock never reads payload */
		expected_target = &target;
		list_add_tail(&candidate.list, &sta->nodes);
		config.band_steering_min_snr = -60;
		config.signal_diff_threshold = 8;
		config.seen_policy_timeout = 30000;
		config.roam_scan_interval = 20000;
		config.roam_trigger_interval = 0;
		config.roam_kick_delay = 10000;
		si->signal = -85;
		si->roam_kick = 0;
		si->bss_transition_response.timestamp = 0;
		usteer_update_time();
		si->connected_since = current_time - 100000;
		directed_calls = 0;
		for (unsigned int mode = 1; mode <= 4; mode++) {
			config.roam_scan_snr = -70;
			config.roam_trigger_snr = -75;
			sta->aggressiveness = mode == 1 ? 1 : 4;
			si->roam_transition_request_validity_end = 0;
			si->roam_transition_start = 0;
			si->roam_state = ROAM_TRIGGER_SCAN_DONE;
			usteer_update_time();
			si->roam_scan_start = current_time - 1000;
			candidate.seen = current_time;
			directed_change = mode == 4 ? 0 : mode;
			usteer_local_node_kick(&ln);
			assert(directed_calls == mode);
			assert((si->kick_time != 0) == (mode == 4));
			assert(si->roam_transition_request_validity_end > current_time);
			assert(si->roam_state == ROAM_TRIGGER_IDLE);
		}
		assert(si->kick_origin == USTEER_KICK_ROAM);
		uint64_t roam_deadline = si->kick_time;
		config.band_steering_interval = 1000;
		usteer_sta_load_each_aggressiveness();
		config.band_steering_interval = 0;
		usteer_sta_load_each_aggressiveness();
		assert(si->kick_time == roam_deadline && si->kick_origin == USTEER_KICK_ROAM);

		/* A3: the actual directed BTM above armed a delayed kick. A
		 * retained MAC override must not keep that authorization alive
		 * after roaming is disabled and re-enabled before a policy tick. */
		config_set_aggressiveness_mac_list(values);
		config.aggressiveness = 0;
		config.roam_scan_snr = config.roam_trigger_snr = 0;
		usteer_sta_load_each_aggressiveness();
		assert(sta->aggressiveness == 4);
		config.roam_scan_snr = -70;
		config.roam_trigger_snr = -75;
		usteer_sta_load_each_aggressiveness();
		assert(sta->aggressiveness == 4);
		puts("A3: disable/re-enable directed roaming with retained MAC override");
		fflush(stdout);
		assert(!si->kick_time && si->kick_origin == USTEER_KICK_NONE);

		/* Band origin: model an already-armed BTM deadline; real band
		 * arming is verified separately in steering_policy.c. */
		config.band_steering_interval = 1000;
		si->kick_time = current_time + 10000;
		si->kick_origin = USTEER_KICK_BAND;
		uint64_t band_deadline = si->kick_time;
		config.roam_scan_snr = config.roam_trigger_snr = 0;
		usteer_sta_load_each_aggressiveness();
		assert(si->kick_time == band_deadline && si->kick_origin == USTEER_KICK_BAND);
		config.band_steering_interval = 0;
		usteer_sta_load_each_aggressiveness();
		config.band_steering_interval = 1000;
		usteer_sta_load_each_aggressiveness();
		assert(!si->kick_time && si->kick_origin == USTEER_KICK_NONE);

		/* Dispatch must also fail closed if reload has not run. */
		si->kick_time = current_time;
		si->kick_origin = USTEER_KICK_BAND;
		config.band_steering_interval = 0;
		unsigned int previous_kicks = kick_calls;
		usteer_local_node_kick(&ln);
		assert(kick_calls == previous_kicks && !si->kick_time);
		si->kick_time = current_time;
		si->kick_origin = USTEER_KICK_ROAM;
		usteer_local_node_kick(&ln);
		assert(kick_calls == previous_kicks && !si->kick_time);
		si->kick_time = current_time;
		usteer_local_node_kick(&ln);
		assert(kick_calls == previous_kicks && !si->kick_time);
		puts("PASS: origin-specific kick cancellation, re-enable and dispatch guards");
		/* Audit r22: a real refusal callback must clear both members
		 * of the pending authorization; acceptance preserves them. */
		struct blob_buf response = {};
		for (unsigned int origin = USTEER_KICK_BAND; origin <= USTEER_KICK_ROAM; origin++) {
			for (unsigned int status = 0; status <= 1; status++) {
				uint64_t deadline = current_time + 10000;
				si->kick_time = deadline;
				si->kick_origin = origin;
				assert(!blob_buf_init(&response, 0));
				assert(!blobmsg_add_string(&response, "address", "02:00:00:00:00:01"));
				assert(!blobmsg_add_u8(&response, "status-code", status));
				usteer_handle_bss_tm_response(&ln, response.head);
				assert(si->bss_transition_response.status_code == status);
				if (!status) {
					assert(si->kick_time == deadline && si->kick_origin == origin);
				} else {
					assert(!si->kick_time);
					puts("A3 residual: rejected BTM clears kick origin");
					fflush(stdout);
					assert(si->kick_origin == USTEER_KICK_NONE);
				}
			}
		}
		blob_buf_free(&response);
		puts("PASS: accepted BTM preserves pending authorization; refusal clears deadline and origin");
		config_set_aggressiveness_mac_list(NULL);
		usteer_pending_kick_cancel(si);
		list_del(&candidate.list);
		expected_target = NULL;
		puts("PASS: directed roaming policy change guards and unchanged active control");
		blob_buf_free(&overrides);
		config = saved;
		usteer_sta_load_each_aggressiveness();
		usteer_sta_disconnected(si);
	}
	usteer_sta_node_cleanup(&ln.node);
	assert(!usteer_sta_get(mac, false));
	/* IDLE does not imply there is no scheduled start callback. */
	ln.req_timer.cb = usteer_local_node_state_next;
	assert(!uloop_timeout_set(&ln.req_timer, 1000));
	usteer_local_node_state_reset(&ln);
	assert(!ln.req_timer.pending);
	/* Actual hostapd status callback sees channel A->B->A. */
	ln.node.freq = 2462;
	ln.node.channel = 11;
	ln.node.op_class = 81;
	usteer_telemetry_context_changed(&ln.node);
	uint64_t generation = ln.node.telemetry_context;
	blob_buf_init(&msg, 0);
	blobmsg_add_u32(&msg, "freq", 2437);
	blobmsg_add_u32(&msg, "channel", 6);
	usteer_local_node_status_cb(&ln.req, 0, msg.head);
	assert(ln.node.freq == 2437 && ln.node.telemetry_context != generation);
	uint64_t second = ln.node.telemetry_context;
	usteer_local_node_status_cb(&ln.req, 0, msg.head);
	assert(ln.node.telemetry_context == second);
	blob_buf_init(&msg, 0);
	blobmsg_add_u32(&msg, "freq", 2462);
	blobmsg_add_u32(&msg, "channel", 11);
	usteer_local_node_status_cb(&ln.req, 0, msg.head);
	assert(ln.node.freq == 2462 && ln.node.telemetry_context != generation &&
		ln.node.telemetry_context != second);
	blob_buf_free(&msg);
	mutation_tests(&ln);
	node_blob_oom_tests(&ln);
	uloop_done();
	puts("PASS: real station lifecycle, allocation failure, invalid event, capability reset, BTM queue bound and duplicate rejection");
	return 0;
}
