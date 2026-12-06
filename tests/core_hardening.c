/* SPDX-License-Identifier: GPL-2.0-only */
/* Include local_node.c to exercise actual private callback helpers.
 * Link the remaining daemon sources, with main renamed; no live ubus or RF. */
#include "../local_node.c"
#include <assert.h>
#include <stdio.h>

static bool fail_alloc;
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
	usteer_sta_disconnected(si);
	assert(!si->rrm && !si->bss_transition && usteer_timeout_isset(&si->timeout));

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
	usteer_sta_node_cleanup(&ln.node);
	assert(!usteer_sta_get(mac, false));
	uloop_done();
	puts("PASS: real station lifecycle, allocation failure, invalid event, capability reset, BTM queue bound and duplicate rejection");
	return 0;
}
