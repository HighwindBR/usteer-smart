/* SPDX-License-Identifier: GPL-2.0-only */
/* Reuse the synthetic client table builder, but run the actual AP allocation
 * and destruction helpers against a disposable private ubusd. */
#define main coverage_fixture_unused
#include "observer_capture_callback.c"
#undef main

static struct sta_info *first(struct usteer_local_node *ln)
{
    const uint8_t mac[6] = {2,0,0,0,0,1};
    struct sta *sta = usteer_sta_get(mac, false);
    assert(sta);
    struct sta_info *si = usteer_sta_info_get(sta, &ln->node, NULL);
    assert(si);
    return si;
}
static struct obs_life_entry read_entry(uint64_t id)
{
    struct obs_life_entry e;
    assert(obs_daemon_read(71, id, &e));
    return e;
}
static struct usteer_local_node *other_ap;
static bool cross_gap, late_disconnect;
static void adversarial_update(struct usteer_node *node, struct sta_info *si)
{
    if (cross_gap) {
        cross_gap = false;
        usteer_telemetry_context_changed(&other_ap->node);
    }
    if (late_disconnect && si->sta->addr[5] == 2) {
        late_disconnect = false;
        struct usteer_local_node *ln = container_of(node, struct usteer_local_node, node);
        usteer_sta_disconnected(first(ln));
    }
}
int main(int argc, char **argv)
{
    assert(argc == 2);
    if (!strcmp(argv[1], "--stop-before-start")) {
        assert(!obs_daemon_session() && !obs_daemon_ready());
        obs_daemon_stop();
        assert(!obs_daemon_start(71) && !obs_daemon_session());
        puts("PASS stop before start cannot resurrect session");
        return 0;
    }
    setvbuf(stdout, NULL, _IONBF, 0);
    usteer_init_defaults();
    config.local_mode = true;
    config.syslog = false;
    uloop_init();
    struct ubus_context *ctx = ubus_connect(argv[1]);
    assert(ctx);
    ubus_ctx = ctx;
    struct usteer_local_node *ln = usteer_get_node(ctx, "hostapd.synthetic-life");
    assert(ln && ln->ev.obj.id && !ln->node.observer_id);
    assert(!obs_daemon_start(71)); /* cannot attach to existing objects */
    usteer_free_node(ctx, ln);
    assert(obs_daemon_start(71) && obs_daemon_session() == 71);
    obs_coverage_enable(&observer_coverage, true);
    ln = usteer_get_node(ctx, "hostapd.synthetic-life");
    assert(ln && ln->ev.obj.id && ln->node.observer_id);
    uint64_t ap = ln->node.observer_id;
    assert(usteer_get_node(ctx, "hostapd.synthetic-life") == ln);
    ln->node.freq = 2462;
    usteer_telemetry_context_changed(&ln->node);
    run_rows(ln, 1, false, false, true);
    struct sta_info *si = first(ln);
    uint64_t id = si->observer_id;
    struct obs_life_entry e = read_entry(id);
    uint64_t client = e.client, epoch = e.epoch;
    assert(e.ap == ap && client == si->sta->observer_id && epoch);
    uint64_t revision = obs_daemon_revision();
    run_rows(ln, 1, false, false, true);
    assert(read_entry(id).epoch == epoch && obs_daemon_revision() == revision);
    run_rows(ln, 0, false, false, false);
    assert(!read_entry(id).epoch && si->connected == STA_NOT_CONNECTED);
    run_rows(ln, 1, false, false, true);
    assert(read_entry(id).epoch > epoch && first(ln)->observer_id == id);
    puts("PASS real AP STA entry allocation and confirmed association/disconnect/repeat");
    epoch = read_entry(id).epoch;
    run_rows(ln, 1, false, true, true);
    assert(!read_entry(id).epoch && si->connected == STA_CONNECTED);
    run_rows(ln, 1, false, false, true);
    assert(read_entry(id).epoch > epoch);
    epoch = read_entry(id).epoch;
    usteer_telemetry_context_changed(&ln->node);
    assert(!read_entry(id).epoch);
    run_rows(ln, 1, false, false, true);
    assert(read_entry(id).epoch > epoch);
    fail_size = sizeof(struct sta_info);
    run_rows(ln, 2, false, false, true);
    assert(!fail_size && !read_entry(id).epoch && ln->node.n_assoc == 1);
    run_rows(ln, 2, false, false, true);
    assert(read_entry(id).epoch && ln->node.n_assoc == 2);
    puts("PASS real malformed/context/OOM gaps revoke epoch without changing legacy outcomes");
    other_ap = usteer_get_node(ctx, "hostapd.synthetic-other");
    assert(other_ap && other_ap->node.observer_id);
    struct usteer_node_handler adversary = { .update_sta = adversarial_update };
    list_add(&adversary.list, &node_handlers);
    cross_gap = true;
    run_rows(ln, 2, false, false, true);
    assert(!cross_gap && ln->node.n_assoc == 2);
    assert(!read_entry(id).epoch); /* unrelated AP context gap fences this attempt */
    list_del(&adversary.list);
    usteer_free_node(ctx, other_ap);
    other_ap = NULL;
    run_rows(ln, 2, false, false, true);
    assert(read_entry(id).epoch);
    puts("PASS cross-AP context gap fences in-flight reconciliation");
    list_add(&adversary.list, &node_handlers);
    late_disconnect = true;
    run_rows(ln, 2, false, false, true);
    assert(!late_disconnect && first(ln)->connected == STA_NOT_CONNECTED);
    assert(!read_entry(id).epoch); /* row changed after accounting */
    const uint8_t second_mac[6] = {2,0,0,0,0,2};
    struct sta *second_sta = usteer_sta_get(second_mac, false);
    assert(second_sta);
    struct sta_info *second_si = usteer_sta_info_get(second_sta, &ln->node, NULL);
    assert(second_si && second_si->connected == STA_CONNECTED);
    assert(!read_entry(second_si->observer_id).epoch); /* no partial commit */
    assert(observer_coverage.result == OBS_COV_INCOMPLETE);
    list_del(&adversary.list);
    run_rows(ln, 2, false, false, true);
    assert(read_entry(id).epoch);
    puts("PASS settled association set rejects late row mutation");
    usteer_free_node(ctx, ln);
    assert(!obs_daemon_read(71, id, &e) && !e.id);
    assert(avl_is_empty(&stations));
    ln = usteer_get_node(ctx, "hostapd.synthetic-life");
    assert(ln && ln->node.observer_id > ap);
    ln->node.freq = 2462;
    usteer_telemetry_context_changed(&ln->node);
    run_rows(ln, 1, false, false, true);
    e = read_entry(first(ln)->observer_id);
    assert(e.id > id && e.client > client && e.ap > ap && e.epoch);
    puts("PASS actual AP and STA destruction/recreation cannot reuse identities");
    run_rows(ln, 65, false, false, true);
    assert(!obs_daemon_ready() && !obs_daemon_revision() && ln->node.n_assoc == 65);
    assert(!obs_daemon_read(71, e.id, &e) && !e.id);
    usteer_free_node(ctx, ln);
    assert(avl_is_empty(&stations) && avl_is_empty(&local_nodes));
    obs_daemon_stop();
    assert(!obs_daemon_start(72) && !obs_daemon_session());
    ubus_free(ctx);
    ubus_ctx = NULL;
    blob_buf_free(&b);
    uloop_done();
    puts("PASS real saturation blocks Observer only, legacy cleanup and one-shot teardown");
    return 0;
}
