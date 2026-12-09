/* SPDX-License-Identifier: GPL-2.0-only */
/* Real libubus, private ubusd, two independent processes. Include the actual
 * netifd implementation so the request lifecycle is exercised end to end. */
#include "../netifd.c"
#include <assert.h>
#include <stdio.h>
#include <unistd.h>
#include <libubox/avl-cmp.h>

/* Real get_telemetry handler, synthetic station/cache population only.
 * Static fixture stays alive until the private server is terminated. */
static void seed_telemetry(void)
{
	enum { N = 64 };
	static struct sta stations[N];
	static struct sta_info entries[N];
	static struct usteer_node node;
	struct usteer_report_metadata m = {};
	unsigned int i;
	usteer_init_defaults();
	current_time = 1000000;
	avl_init(&local_nodes, avl_strcmp, false, NULL);
	node.avl.key = "hostapd.synthetic-a02";
	node.freq = 5745; node.bssid[5] = 0x55;
	strcpy(node.ssid, "lab");
	INIT_LIST_HEAD(&node.measurements);
	INIT_LIST_HEAD(&node.sta_info);
	assert(!avl_insert(&local_nodes, &node.avl));
	m.present = (1U << REPORT_OP_CLASS) | (1U << REPORT_CHANNEL) |
		(1U << REPORT_START_TIME) | (1U << REPORT_DURATION) | (1U << REPORT_MODE);
	m.value[REPORT_OP_CLASS] = 124; m.value[REPORT_CHANNEL] = 149;
	m.value[REPORT_DURATION] = 50;
	for (i = 0; i < N; i++) {
		struct sta *s = &stations[i];
		struct sta_info *si = &entries[i];
		s->addr[0] = 2; s->addr[5] = i;
		INIT_LIST_HEAD(&s->measurements); INIT_LIST_HEAD(&s->nodes);
		si->sta = s; si->node = &node; si->connected = STA_CONNECTED;
		si->signal = -53; si->association_epoch = 1;
		list_add_tail(&si->list, &s->nodes);
		list_add_tail(&si->node_list, &node.sta_info);
		m.value[REPORT_START_TIME] = i + 1;
		usteer_request_finish(usteer_request_begin(MEAS_SOURCE_BEACON, s->addr, node.bssid,
			"lab", 1, 124, 149, 50, current_time), 0);
		assert(usteer_telemetry_add(s, &node, &node, MEAS_SOURCE_BEACON, 138, 0, current_time, &m));
	}
	usteer_ubus_init(ubus_ctx);
}

static struct ubus_request_data deferred;
static bool held, in_sync, data_seen, removed, notified, config_invoked;
static struct ubus_object victim;
static struct ubus_request config_req;

/* Model an ordinary inbound configuration INVOKE, not a DATA callback.
 * No daemon policy or production configuration is modified. */
static int client_config(struct ubus_context *ctx, struct ubus_object *obj,
	struct ubus_request_data *req, const char *method, struct blob_attr *msg)
{
	assert(!in_sync && !config_invoked);
	config_invoked = true;
	return 0;
}
static const struct ubus_method config_methods[] = {
	UBUS_METHOD_NOARG("update_config", client_config),
};
static struct ubus_object_type config_type = UBUS_OBJECT_TYPE("lab.config", config_methods);
static struct ubus_object config_obj = {
	.name = "lab.config", .type = &config_type,
	.methods = config_methods, .n_methods = ARRAY_SIZE(config_methods),
};
static int server_hold(struct ubus_context *ctx, struct ubus_object *obj,
	struct ubus_request_data *req, const char *method, struct blob_attr *msg)
{
	assert(!held);
	ubus_defer_request(ctx, req, &deferred);
	held = true;
	return 0;
}
static int server_flush(struct ubus_context *ctx, struct ubus_object *obj,
	struct ubus_request_data *req, const char *method, struct blob_attr *msg)
{
	struct blob_buf reply = {};
	assert(held);
	blob_buf_init(&reply, 0);
	blobmsg_add_u32(&reply, "marker", 42);
	assert(!ubus_send_reply(ctx, &deferred, reply.head));
	if (victim.id) {
		uint32_t config_id;
		/* Send the INVOKE before returning the synchronous flush STATUS.
		 * Never wait synchronously for the client: its dispatch is deferred. */
		assert(!ubus_lookup_id(ctx, "lab.config", &config_id));
		assert(!ubus_invoke_async(ctx, config_id, "update_config", NULL, &config_req));
		ubus_complete_request_async(ctx, &config_req);
		assert(!ubus_notify(ctx, &victim, "lab-notification", reply.head, -1));
		assert(!ubus_remove_object(ctx, &victim));
	}
	blob_buf_free(&reply);
	/* Leave original request outstanding until finish. */
	return 0;
}
static int server_finish(struct ubus_context *ctx, struct ubus_object *obj,
	struct ubus_request_data *req, const char *method, struct blob_attr *msg)
{
	assert(held);
	ubus_complete_deferred_request(ctx, &deferred, 0);
	held = false;
	return 0;
}
static const struct ubus_method worker_methods[] = {
	UBUS_METHOD_NOARG("status", server_hold),
	UBUS_METHOD_NOARG("flush", server_flush),
	UBUS_METHOD_NOARG("finish", server_finish),
};
static struct ubus_object_type worker_type = UBUS_OBJECT_TYPE("network.wireless", worker_methods);
static struct ubus_object worker = {
	.name = "network.wireless", .type = &worker_type,
	.methods = worker_methods, .n_methods = ARRAY_SIZE(worker_methods),
};
static const struct ubus_method victim_methods[] = {
	UBUS_METHOD_NOARG("noop", server_finish),
};
static struct ubus_object_type victim_type = UBUS_OBJECT_TYPE("lab.victim", victim_methods);
static struct ubus_object victim = {
	.name = "lab.victim", .type = &victim_type,
	.methods = victim_methods, .n_methods = ARRAY_SIZE(victim_methods),
};
static void removal(struct ubus_context *ctx, struct ubus_subscriber *s, uint32_t id)
{
	assert(!in_sync);
	removed = true;
}
static int notification(struct ubus_context *ctx, struct ubus_object *obj,
	struct ubus_request_data *req, const char *method, struct blob_attr *msg)
{
	assert(!in_sync);
	assert(!strcmp(method, "lab-notification"));
	notified = true;
	return 0;
}
static void observe_data(struct ubus_request *req, int type, struct blob_attr *msg)
{
	assert(in_sync);
	data_seen = true;
	netifd_status_cb(req, type, msg);
}
static void call(uint32_t id, const char *method)
{
	assert(!in_sync);
	in_sync = true;
	assert(!ubus_invoke(ubus_ctx, id, method, NULL, NULL, NULL, 2000));
	in_sync = false;
}
int main(int argc, char **argv)
{
	struct ubus_subscriber sub = {};
	struct usteer_local_node *ln;
	uint32_t worker_id, victim_id;
	assert(argc == 3);
	uloop_init();
	ubus_ctx = ubus_connect(argv[2]);
	assert(ubus_ctx);
	ubus_add_uloop(ubus_ctx);
	if (!strcmp(argv[1], "server")) {
		assert(!ubus_add_object(ubus_ctx, &worker));
		assert(!ubus_add_object(ubus_ctx, &victim));
		seed_telemetry();
		puts("READY"); fflush(stdout);
		uloop_run();
		return 0;
	}
	assert(!ubus_lookup_id(ubus_ctx, "network.wireless", &worker_id));
	assert(!ubus_lookup_id(ubus_ctx, "lab.victim", &victim_id));
	sub.cb = notification; sub.remove_cb = removal;
	assert(!ubus_register_subscriber(ubus_ctx, &sub));
	assert(!ubus_subscribe(ubus_ctx, &sub, victim_id));
	assert(!ubus_add_object(ubus_ctx, &config_obj));
	ln = calloc(1, sizeof(*ln));
	assert(ln);
	ln->iface = "lab0";
	netifd_update_node(&ln->node);
	assert(ln->netifd.req_pending);
	ln->netifd.req.data_cb = observe_data;
	call(worker_id, "flush");
	assert(data_seen && !removed && !notified && !config_invoked);
	assert(ln->netifd.req_pending); /* DATA alone must not clear it. */
	/* Free AP between DATA and STATUS. Real abort removes pending request. */
	netifd_free_node(&ln->node);
	assert(!ln->netifd.req_pending && list_empty(&ubus_ctx->requests));
	free(ln);
	call(worker_id, "finish"); /* late STATUS must not reach freed storage */
	uloop_run_timeout(100);
	assert(removed && notified && config_invoked);
	puts("PASS: real ubus INVOKE deferred during synchronous RPC and dispatched afterwards");
	puts("PASS: real ubus DATA reenters synchronous RPC; notification and removal deferred; late STATUS after AP cleanup");
	/* Normal completion path: pending remains until terminal STATUS. */
	ln = calloc(1, sizeof(*ln));
	assert(ln);
	ln->iface = "lab0";
	data_seen = false;
	netifd_update_node(&ln->node);
	assert(ln->netifd.req_pending);
	ln->netifd.req.data_cb = observe_data;
	call(worker_id, "flush");
	assert(data_seen && ln->netifd.req_pending);
	call(worker_id, "finish");
	assert(!ln->netifd.req_pending && list_empty(&ubus_ctx->requests));
	netifd_free_node(&ln->node);
	free(ln);
	assert(!ubus_remove_object(ubus_ctx, &config_obj));
	assert(!ubus_unregister_subscriber(ubus_ctx, &sub));
	ubus_free(ubus_ctx);
	ubus_ctx = NULL;
	blob_buf_free(&b);
	uloop_done();
	puts("PASS: real async request terminal completion and cleanup");
	return 0;
}
