/* SPDX-License-Identifier: GPL-2.0-only */
/* Real policy, band steering and BTM construction; intercepted hostapd RPC. */
#include "../usteer.h"
#include "../node.h"
#include "../event.h"
#include <libubox/avl-cmp.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <libubox/blobmsg_json.h>

struct usteer_config config;
struct ubus_context *ubus_ctx;
uint64_t current_time = 1000000;
struct avl_tree local_nodes;
static int calls, rpc_result, last_count, last_imminent;
static struct sta_info *change_during_rpc;
static bool reconnect_during_rpc, kick_rpc;
static struct sta *policy_change_during_rpc;
static unsigned int new_aggressiveness;
static bool disable_band_during_rpc, revise_policy_during_rpc;
static uint32_t last_timer, last_validity;
static struct uevent last_event;

/* Capture the exact policy event before serialization; no hostapd action. */
void usteer_event(struct uevent *ev)
{
	last_event = *ev;
}

void debug_msg(int level, const char *func, int line, const char *format, ...)
{
	(void)level; (void)func; (void)line; (void)format;
}
int usteer_local_node_get_beacon_interval(struct usteer_local_node *ln)
{
	return ln->beacon_interval > 0 ? ln->beacon_interval : 100;
}
struct usteer_node *usteer_node_get_next_neighbor(struct usteer_node *current, struct usteer_node *last)
{
	(void)current; (void)last;
	return NULL;
}
/* Model a disconnect callback for this policy-only fixture. The actual
 * disconnect implementation is also exercised by core_hardening.c. */
void usteer_sta_disconnected(struct sta_info *si)
{
	si->association_epoch++;
	si->connected = STA_NOT_CONNECTED;
	si->connected_since = 0;
	usteer_pending_kick_cancel(si);
	si->bss_transition = false;
	si->diag_band = DIAG_NOT_EVALUATED;
	si->roam_state = ROAM_TRIGGER_IDLE;
}

static void mutate_association(void)
{
	struct sta_info *si = change_during_rpc;
	if (!si)
		return;
	change_during_rpc = NULL;
	usteer_sta_disconnected(si);
	if (reconnect_during_rpc) {
		si->connected = STA_CONNECTED;
		si->connected_since = current_time;
		si->bss_transition = true;
	}
}
int ubus_invoke_fd(struct ubus_context *ctx, uint32_t obj, const char *method,
		   struct blob_attr *msg, ubus_data_handler_t cb, void *priv, int timeout, int fd)
{
	enum { NR, IMMINENT, TIMER, VALIDITY, MAX };
	static const struct blobmsg_policy p[MAX] = {
		[NR] = { "neighbors", BLOBMSG_TYPE_ARRAY },
		[IMMINENT] = { "disassociation_imminent", BLOBMSG_TYPE_BOOL },
		[TIMER] = { "disassociation_timer", BLOBMSG_TYPE_INT32 },
		[VALIDITY] = { "validity_period", BLOBMSG_TYPE_INT32 },
	};
	struct blob_attr *tb[MAX];
	(void)ctx; (void)obj; (void)cb; (void)priv; (void)timeout; (void)fd;
	if (kick_rpc) {
		assert(!strcmp(method, "del_client"));
		mutate_association();
		return rpc_result;
	}
	assert(!strcmp(method, "bss_transition_request"));
	assert(!blobmsg_parse(p, MAX, tb, blob_data(msg), blob_len(msg)));
	assert(tb[NR] && tb[IMMINENT] && tb[VALIDITY]);
	last_count = blobmsg_check_array(tb[NR], BLOBMSG_TYPE_STRING);
	last_imminent = blobmsg_get_u8(tb[IMMINENT]);
	last_timer = tb[TIMER] ? blobmsg_get_u32(tb[TIMER]) : 0;
	last_validity = blobmsg_get_u32(tb[VALIDITY]);
	calls++;
	mutate_association();
	/* Model a policy change while waiting for the hostapd reply.
	 * This fixture does not establish real config RPC reentrancy. */
	if (policy_change_during_rpc) {
		policy_change_during_rpc->aggressiveness = new_aggressiveness;
		policy_change_during_rpc = NULL;
	}
	if (disable_band_during_rpc) {
		config.band_steering_interval = 0;
		disable_band_during_rpc = false;
	}
	if (revise_policy_during_rpc) {
		/* Model accepted config transitions whose final values match
		 * the original policy, e.g. disable then re-enable. */
		usteer_policy_config_generation += 2;
		revise_policy_during_rpc = false;
	}
	return rpc_result;
}
static void add_node(struct usteer_local_node *ln, const char *name, int freq)
{
	memset(ln, 0, sizeof(*ln));
	ln->node.avl.key = name;
	ln->node.freq = freq;
	strcpy(ln->node.ssid, "lab");
	ln->beacon_interval = 100;
	INIT_LIST_HEAD(&ln->node.sta_info);
	assert(!avl_insert(&local_nodes, &ln->node.avl));
}
static void add_report(struct usteer_local_node *ln, struct blob_buf *buf, const char *hex)
{
	void *a;
	blob_buf_init(buf, 0);
	a = blobmsg_open_array(buf, "value");
	blobmsg_add_string(buf, NULL, "02:00:00:00:00:01");
	blobmsg_add_string(buf, NULL, "lab");
	blobmsg_add_string(buf, NULL, hex);
	blobmsg_close_array(buf, a);
	ln->node.rrm_nr = blob_data(buf->head);
}
static void run_cycle(struct usteer_local_node *src)
{
	src->band_steering_interval = 1;
	usteer_band_steering_perform_steer(src);
}
static void test_candidate_policy(void)
{
	struct usteer_node low = { .freq = 2462, .noise = -95 };
	struct usteer_node high = { .freq = 5745, .noise = -95 };
	struct usteer_node alternative = { .freq = 5180, .noise = -95 };
	struct sta station = {};
	struct sta_info cur = { .sta = &station, .node = &low, .signal = -70 };
	struct sta_info best = { .sta = &station, .node = &high, .signal = -55 };
	struct sta_info last = { .sta = &station, .node = &alternative, .signal = -59 };
	struct usteer_config saved = config;
	int before = calls;

	memset(&config, 0, sizeof(config));
	config.seen_policy_timeout = 30000;
	config.band_steering_min_snr = -60;
	config.min_connect_snr = -90;
	config.max_retry_band = 5;
	config.probe_steering = true;
	config.assoc_steering = true;
	strcpy(low.ssid, "lab");
	strcpy(high.ssid, "lab");
	strcpy(alternative.ssid, "lab");
	cur.created = best.created = last.created = current_time - 1000;
	cur.seen = best.seen = last.seen = current_time;
	INIT_LIST_HEAD(&station.nodes);
	list_add_tail(&cur.list, &station.nodes);
	list_add_tail(&best.list, &station.nodes);
	list_add_tail(&last.list, &station.nodes);

	/* Eligibility matrix, with the second candidate initially disabled. */
	alternative.disabled = true;
	assert(!usteer_check_request(&cur, EVENT_TYPE_PROBE));
	assert(last_event.reason == UEV_REASON_BETTER_CANDIDATE);
	assert(last_event.si_other == &best);
	assert(last_event.select_reasons & (1u << UEV_SELECT_REASON_BAND));
	best.signal = -61;
	assert(usteer_check_request(&cur, EVENT_TYPE_PROBE));
	best.signal = NO_SIGNAL;
	assert(usteer_check_request(&cur, EVENT_TYPE_PROBE));
	best.signal = -55;
	best.seen = current_time - 30001;
	assert(usteer_check_request(&cur, EVENT_TYPE_PROBE));
	best.seen = current_time + 1;
	assert(usteer_check_request(&cur, EVENT_TYPE_PROBE));
	best.seen = current_time;
	strcpy(high.ssid, "other");
	assert(usteer_check_request(&cur, EVENT_TYPE_PROBE));
	strcpy(high.ssid, "lab");
	high.max_assoc = high.n_assoc = 1;
	assert(usteer_check_request(&cur, EVENT_TYPE_PROBE));
	high.max_assoc = high.n_assoc = 0;
	config.min_snr = -54;
	assert(usteer_check_request(&cur, EVENT_TYPE_PROBE));
	config.min_snr = 0;

	/* Healthy high band is not moved back based on RSSI alone. */
	config.signal_diff_threshold = 8;
	cur.signal = -40;
	assert(usteer_check_request(&best, EVENT_TYPE_PROBE));
	best.signal = -75;
	assert(!usteer_check_request(&best, EVENT_TYPE_PROBE));
	best.signal = -55;
	cur.signal = -70;

	/* Disabled probe/assoc steering accepts even a viable candidate.
	 * An explicit min_snr still rejects association independently. */
	config.probe_steering = config.assoc_steering = false;
	assert(usteer_check_request(&cur, EVENT_TYPE_PROBE));
	assert(usteer_check_request(&cur, EVENT_TYPE_ASSOC));
	assert(usteer_check_request(&cur, EVENT_TYPE_AUTH));
	config.min_snr = -65;
	assert(!usteer_check_request(&cur, EVENT_TYPE_ASSOC));
	assert(last_event.reason == UEV_REASON_LOW_SIGNAL);
	config.min_snr = 0;
	config.probe_steering = config.assoc_steering = true;
	assert(calls == before);
	puts("PASS: cross-band eligibility, stale/future/missing samples, SSID, capacity and request observe flags");
	fflush(stdout);

	/* RED: event must identify the winner, not last eligible entry.
	 * Both candidates qualify; higher RSSI wins among band reasons. */
	alternative.disabled = false;
	assert(!usteer_check_request(&cur, EVENT_TYPE_PROBE));
	assert(last_event.si_other == &best);
	assert(last_event.select_reasons & (1u << UEV_SELECT_REASON_BAND));
	/* The winner and reason mask must agree even when a later candidate
	 * has a stronger RSSI but lacks the preferred-band reason. */
	alternative.freq = 2412;
	last.signal = -40;
	assert(!usteer_check_request(&cur, EVENT_TYPE_PROBE));
	assert(last_event.si_other == &best);
	assert(last_event.select_reasons & (1u << UEV_SELECT_REASON_BAND));
	/* Reversing list traversal must not change a non-tied winner. */
	list_del(&last.list);
	list_add(&last.list, &station.nodes);
	assert(!usteer_check_request(&cur, EVENT_TYPE_PROBE));
	assert(last_event.si_other == &best);
	assert(last_event.select_reasons & (1u << UEV_SELECT_REASON_BAND));
	high.disabled = true;
	assert(!usteer_check_request(&cur, EVENT_TYPE_PROBE));
	assert(last_event.si_other == &last);
	assert(last_event.select_reasons == (1u << UEV_SELECT_REASON_SIGNAL));
	alternative.disabled = true;
	assert(usteer_check_request(&cur, EVENT_TYPE_PROBE));
	assert(!last_event.si_other && !last_event.select_reasons);
	puts("PASS: cross-band event identifies selected winner and matching reasons");
	config = saved;
}

int main(void)
{
	struct usteer_local_node src, dst, extra;
	struct sta sta = {};
	struct sta_info si = {};
	struct blob_buf b1 = {}, b2 = {};
	avl_init(&local_nodes, avl_strcmp, false, NULL);
	add_node(&src, "hostapd.lab24", 2462);
	add_node(&dst, "hostapd.lab5", 5745);
	add_node(&extra, "hostapd.lab5b", 5180);
	si.sta = &sta; si.node = &src.node; si.signal = -55;
	si.connected = STA_CONNECTED; si.connected_since = current_time - 100000;
	si.bss_transition = true; sta.seen_5ghz = true;
	sta.aggressiveness = 1;
	list_add(&si.node_list, &src.node.sta_info);
	config.max_neighbor_reports = 1;
	config.band_steering_interval = 1000;
	config.local_sta_update = 1000;
	config.roam_trigger_interval = 60000;
	config.roam_kick_delay = 10000;
	config.steer_reject_timeout = 300000;
	assert(usteer_policy_can_perform_roam(&si));
	run_cycle(&src);
	assert(calls == 0 && !si.kick_time);
	assert(usteer_ubus_bss_transition_request(&si, 1, false, 0, true, 100, &dst.node) == UBUS_STATUS_NOT_FOUND);
	add_report(&dst, &b1, "");
	assert(usteer_ubus_band_steering_request(&si, 0, false, 0, true, 100) == UBUS_STATUS_NOT_FOUND);
	assert(calls == 0);
	add_report(&dst, &b1, "02000000000100000000809509");
	add_report(&extra, &b2, "02000000000200000000802409");
	dst.node.disabled = true; extra.node.disabled = true;
	run_cycle(&src); assert(calls == 0);
	dst.node.disabled = false; extra.node.disabled = false;
	for (uint32_t level = 0; level <= 4; level++) {
		int prev = calls;
		sta.aggressiveness = level;
		si.roam_transition_request_validity_end = 0;
		si.kick_time = 0;
		run_cycle(&src);
		assert(calls == prev + (level != 0));
		if (level == 0) continue;
		assert(last_count == 1 && last_validity == 100);
		assert(last_imminent == (level >= 2));
		assert(last_timer == (level >= 3 ? 100U : 0U));
		assert((si.kick_time != 0) == (level == 4));
		assert(!usteer_policy_can_perform_roam(&si));
	}
	si.kick_time = 0; si.roam_transition_request_validity_end = 0;
	rpc_result = UBUS_STATUS_TIMEOUT;
	run_cycle(&src);
	assert(!si.kick_time && !usteer_policy_can_perform_roam(&si));
	rpc_result = 0;
	si.roam_transition_request_validity_end = 0;
	sta.aggressiveness = 1;
	si.bss_transition_response.timestamp = current_time - 1000;
	si.bss_transition_response.status_code = 0;
	assert(!usteer_policy_can_perform_roam(&si));
	si.bss_transition_response.timestamp = current_time - 300000;
	assert(usteer_policy_can_perform_roam(&si));
	si.bss_transition_response.status_code = 7;
	si.bss_transition_response.timestamp = current_time - 1000;
	assert(!usteer_policy_can_perform_roam(&si));
	si.bss_transition_response.timestamp = 0;
	si.signal = NO_SIGNAL;
	assert(!usteer_policy_can_perform_roam(&si));
	si.signal = -55;
	si.band_steering.signal_threshold = NO_SIGNAL;
	config.band_steering_signal_threshold = 5;
	config.band_steering_min_snr = -60;
	usteer_band_steering_sta_update(&si);
	assert(si.band_steering.signal_threshold == -55);
	si.signal = -51;
	usteer_band_steering_sta_update(&si);
	assert(si.band_steering.below_snr);
	si.band_steering.below_snr = false;
	si.signal = -50;
	usteer_band_steering_sta_update(&si);
	assert(!si.band_steering.below_snr);
	/* Observe real RPC results; then overflow the bounded history. */
	struct blob_buf diag = {};
	blob_buf_init(&diag, 0);
	usteer_diag_dump(&diag);
	char *json = blobmsg_format_json(diag.head, true);
	assert(json);
	puts(json);
	free(json);
	blob_buf_free(&diag);
	for (unsigned int i = 0; i < USTEER_DIAG_CAPACITY + 20; i++)
		usteer_diag_record(&si, DIAG_RESPONSE, i % 2 ? 7 : 0);
	blob_buf_init(&diag, 0);
	usteer_diag_dump(&diag);
	json = blobmsg_format_json(diag.head, true);
	assert(json);
	puts(json);
	free(json);
	blob_buf_free(&diag);
	assert(usteer_policy_can_perform_roam(&si));

	/* After original diagnostic snapshots, so their counters are unchanged. */
	config.band_steering_signal_threshold = 0;
	si.band_steering.below_snr = false;
	sta.aggressiveness = 4;
	si.kick_time = 0;
	si.roam_transition_request_validity_end = 0;
	change_during_rpc = &si;
	reconnect_during_rpc = true;
	run_cycle(&src);
	assert(si.connected == STA_CONNECTED && si.connected_since == current_time);
	assert(!si.kick_time && !si.roam_transition_request_validity_end);
	assert(si.diag_band == DIAG_NOT_EVALUATED);
	si.connected_since = current_time - 100000;
	change_during_rpc = &si;
	reconnect_during_rpc = false;
	run_cycle(&src);
	assert(si.connected == STA_NOT_CONNECTED && !si.kick_time);
	assert(!si.roam_transition_request_validity_end);
	si.connected = STA_CONNECTED; si.connected_since = current_time - 100000;
	si.bss_transition = true;
	kick_rpc = true;
	si.kick_time = current_time;
	rpc_result = UBUS_STATUS_TIMEOUT;
	usteer_ubus_kick_client(&si, 1);
	assert(si.connected == STA_CONNECTED && !si.kick_time && !si.kick_count);
	rpc_result = 0;
	change_during_rpc = &si; reconnect_during_rpc = true;
	usteer_ubus_kick_client(&si, 1);
	assert(si.connected == STA_CONNECTED && si.connected_since == current_time && !si.kick_count);
	usteer_ubus_kick_client(&si, 1);
	assert(si.connected == STA_NOT_CONNECTED && si.kick_count == 1);
	puts("PASS: changed association during BTM and kick RPC, no stale kick or false disconnect on RPC failure");

	/* The original BTM was issued at level one, without imminent
	 * disassociation. A subsequent level four is not authority to
	 * arm a forced kick from that older decision. */
	kick_rpc = false;
	si.connected = STA_CONNECTED;
	si.connected_since = current_time - 100000;
	si.bss_transition = true;
	si.kick_time = si.roam_transition_request_validity_end = 0;
	si.roam_kick = 0;
	sta.aggressiveness = 1;
	policy_change_during_rpc = &sta;
	new_aggressiveness = 4;
	int before = calls;
	run_cycle(&src);
	assert(calls == before + 1 && !last_imminent && !last_timer);
	assert(sta.aggressiveness == 4);
	puts("PASS: modeled policy change during non-coercive BTM RPC");
	fflush(stdout);
	assert(!si.kick_time);

	/* Disabling the band policy while its level-four BTM is pending
	 * must also prevent a delayed local kick from being armed. */
	si.roam_transition_request_validity_end = 0;
	disable_band_during_rpc = true;
	before = calls;
	run_cycle(&src);
	assert(calls == before + 1 && last_imminent && last_timer);
	assert(!config.band_steering_interval);
	assert(!si.kick_time);
	config.band_steering_interval = 1000;
	si.roam_transition_request_validity_end = 0;
	revise_policy_during_rpc = true;
	before = calls;
	run_cycle(&src);
	assert(calls == before + 1 && last_imminent && last_timer);
	assert(!si.kick_time);
	/* Unchanged level-four policy still arms a legitimate kick. */
	si.roam_transition_request_validity_end = 0;
	before = calls;
	run_cycle(&src);
	assert(calls == before + 1 && si.kick_time);
	assert(si.kick_origin == USTEER_KICK_BAND);
	puts("PASS: obsolete BTM completion cannot arm delayed kick");
	puts("PASS: unchanged active BTM policy preserves valid delayed kick");
	blob_buf_free(&b1); blob_buf_free(&b2);
	puts("PASS: real policy/BTM functions, candidate limits, levels 0-4, RPC failure and cooldown");
	test_candidate_policy();
	return 0;
}
