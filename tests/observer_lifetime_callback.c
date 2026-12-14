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
static bool collection_hook_seen;
static void collect_during_reconcile(struct usteer_node *node, struct sta_info *si)
{
    (void)node;
    collection_hook_seen=true;
    usteer_sta_info_update(si,-61,true); /* synthetic accepted average */
    struct obs_uplink_capture cap;
    assert(!obs_daemon_uplink_read(si,observer_now(),&cap));
}
static struct usteer_report_metadata beacon_meta(uint64_t start)
{
    struct usteer_report_metadata m={.present=(1u<<REPORT_OP_CLASS)|(1u<<REPORT_CHANNEL)|
        (1u<<REPORT_START_TIME)|(1u<<REPORT_DURATION)|(1u<<REPORT_MODE)};
    m.value[REPORT_OP_CLASS]=81; m.value[REPORT_CHANNEL]=11;
    m.value[REPORT_START_TIME]=start; m.value[REPORT_DURATION]=10;
    return m;
}
static void downlink_fixture(struct ubus_context *ctx)
{
    assert(obs_daemon_start(71));
    obs_daemon_coverage_set(true);
    struct usteer_local_node *ln=usteer_get_node(ctx,"hostapd.synthetic-down");
    struct usteer_local_node *target=usteer_get_node(ctx,"hostapd.synthetic-target");
    assert(ln && target);
    const uint8_t receiver_bssid[6]={2,0,0,0,1,1},target_bssid[6]={2,0,0,0,1,2};
    memcpy(ln->node.bssid,receiver_bssid,6); memcpy(target->node.bssid,target_bssid,6);
    ln->node.freq=target->node.freq=2462;
    usteer_telemetry_context_changed(&ln->node);
    usteer_telemetry_context_changed(&target->node);
    run_rows(ln,1,false,false,true);
    struct sta_info *si=first(ln);
    struct obs_downlink_capture a,b,link;
    struct usteer_report_metadata m=beacon_meta(11), m2=beacon_meta(22);
    usteer_update_time();
    struct usteer_measurement_report *mr=usteer_telemetry_add(si->sta,&target->node,&ln->node,
        MEAS_SOURCE_BEACON,100,40,current_time,&m);
    assert(mr && obs_daemon_downlink_read(mr,MEAS_SOURCE_BEACON,observer_now(),&a));
    assert(a.receiver==ln->node.observer_id && a.target==target->node.observer_id &&
        a.entry==si->observer_id && a.epoch==read_entry(si->observer_id).epoch &&
        a.legacy_epoch==si->association_epoch && a.received_ms==mr->samples[MEAS_SOURCE_BEACON].received_ms &&
        a.receipt_ms>=a.received_ms && a.rcpi==100 && a.rsni==40 &&
        (a.quality_flags&QUALITY_CORRELATION)); /* provenance, no request authority */
    assert(!obs_daemon_downlink_read(mr,MEAS_SOURCE_BEACON,a.received_ms+OBS_DOWNLINK_CAPTURE_TTL_MS,&b));
    assert(!b.capture_id);
    puts("PASS actual accepted beacon binds original receiver/target and two epoch domains without claiming quality");
    usteer_update_time();
    assert(usteer_telemetry_add(si->sta,&target->node,&ln->node,MEAS_SOURCE_BEACON,100,40,current_time,&m)==mr);
    assert(obs_daemon_downlink_read(mr,MEAS_SOURCE_BEACON,observer_now(),&b) &&
        b.capture_id==a.capture_id && b.received_ms==a.received_ms && b.receipt_ms==a.receipt_ms &&
        (b.quality_flags&QUALITY_REPEAT));
    usteer_update_time();
    assert(usteer_telemetry_add(si->sta,&target->node,&ln->node,MEAS_SOURCE_BEACON,101,40,current_time,&m2)==mr);
    assert(obs_daemon_downlink_read(mr,MEAS_SOURCE_BEACON,observer_now(),&b) && b.capture_id>a.capture_id);
    a=b;
    usteer_update_time();
    assert(usteer_telemetry_add(si->sta,&target->node,&ln->node,MEAS_SOURCE_BEACON,100,40,current_time,&m)==mr);
    assert(mr->displaced_repeat_count==1 && obs_daemon_downlink_read(mr,MEAS_SOURCE_BEACON,observer_now(),&b) &&
        b.capture_id==a.capture_id && b.received_ms==a.received_ms && b.rcpi==101);
    puts("PASS actual possible and displaced beacon repeat preserve accepted token and original reception time");
    struct usteer_report_metadata lm={.present=1u<<REPORT_DIALOG_TOKEN};
    lm.value[REPORT_DIALOG_TOKEN]=7;
    usteer_update_time();
    struct usteer_measurement_report *lr=usteer_telemetry_add(si->sta,&ln->node,&ln->node,
        MEAS_SOURCE_LINK,99,39,current_time,&lm);
    assert(lr && obs_daemon_downlink_read(lr,MEAS_SOURCE_LINK,observer_now(),&link));
    assert(link.receiver==link.target && link.capture_id>a.capture_id &&
        obs_daemon_downlink_read(mr,MEAS_SOURCE_BEACON,observer_now(),&b) && b.capture_id==a.capture_id);
    usteer_measurement_report_del(lr);
    lr=usteer_measurement_report_get(si->sta,&ln->node,true);
    assert(lr && !obs_daemon_downlink_read(lr,MEAS_SOURCE_LINK,observer_now(),&b));
    usteer_update_time();
    assert(usteer_telemetry_add(si->sta,&ln->node,&ln->node,MEAS_SOURCE_LINK,99,39,current_time,&lm)==lr);
    assert(obs_daemon_downlink_read(lr,MEAS_SOURCE_LINK,observer_now(),&b) && b.capture_id>link.capture_id);
    puts("PASS actual link/beacon distinct streams and report deletion/recreation cannot reuse provenance");
    usteer_sta_disconnected(si);
    usteer_update_time(); lm.value[REPORT_DIALOG_TOKEN]++;
    assert(usteer_telemetry_add(si->sta,&ln->node,&ln->node,MEAS_SOURCE_LINK,98,39,current_time,&lm)==lr);
    assert(!obs_daemon_downlink_read(lr,MEAS_SOURCE_LINK,observer_now(),&b));
    run_rows(ln,1,false,false,true);
    assert(!obs_daemon_downlink_read(lr,MEAS_SOURCE_LINK,observer_now(),&b));
    usteer_update_time();
    assert(usteer_telemetry_add(si->sta,&ln->node,&ln->node,MEAS_SOURCE_LINK,98,39,current_time,&lm)==lr);
    assert(obs_daemon_downlink_read(lr,MEAS_SOURCE_LINK,observer_now(),&b));
    usteer_telemetry_context_changed(&target->node);
    assert(!obs_daemon_downlink_read(lr,MEAS_SOURCE_LINK,observer_now(),&b));
    run_rows(ln,1,false,false,true);
    assert(!obs_daemon_downlink_read(lr,MEAS_SOURCE_LINK,observer_now(),&b));
    puts("PASS actual pre-association reception and context gap never gain a retrospective binding");
    /* Ambiguous target identities are not accepted even if the legacy
     * report path selects an object. Context transition precedes mutation. */
    usteer_telemetry_context_changed(&target->node);
    memcpy(target->node.bssid,receiver_bssid,6);
    run_rows(ln,1,false,false,true);
    usteer_update_time(); lm.value[REPORT_DIALOG_TOKEN]++;
    assert(usteer_telemetry_add(si->sta,&ln->node,&ln->node,MEAS_SOURCE_LINK,98,39,current_time,&lm)==lr);
    assert(!obs_daemon_downlink_read(lr,MEAS_SOURCE_LINK,observer_now(),&b));
    usteer_telemetry_context_changed(&target->node);
    memcpy(target->node.bssid,target_bssid,6);
    run_rows(ln,1,false,false,true);
    assert(!obs_daemon_downlink_read(lr,MEAS_SOURCE_LINK,observer_now(),&b));
    puts("PASS duplicate local BSSID refuses downlink provenance and later uniqueness does not relabel");
    usteer_free_node(ctx,target); usteer_free_node(ctx,ln);
    assert(avl_is_empty(&stations) && avl_is_empty(&local_nodes));
    obs_daemon_coverage_set(false); obs_daemon_stop();
    printf("PASS downlink fixed ledger budget: record bytes=%zu table bytes=%zu\n",
        sizeof(a),sizeof(a)*OBS_DOWNLINK_CAPTURE_MAX);
}
/* Actual legacy report objects and actual acceptance hooks, synthetic data.
 * Fill all ledger slots with 32 clients x two independent report sources,
 * then prove that an extra valid report remains legacy-visible, not evicted. */
static void downlink_capacity_fixture(struct ubus_context *ctx)
{
    assert(obs_daemon_start(71));
    obs_daemon_coverage_set(true);
    struct usteer_local_node *ln=usteer_get_node(ctx,"hostapd.synthetic-down-capacity");
    assert(ln);
    const uint8_t bssid[6]={2,0,0,0,1,3};
    memcpy(ln->node.bssid,bssid,6); ln->node.freq=2462;
    usteer_telemetry_context_changed(&ln->node);
    run_rows(ln,33,false,false,true);
    assert(ln->node.n_assoc==33 && obs_daemon_ready());
    struct usteer_measurement_report *rows[33];
    struct obs_downlink_capture cap;
    uint64_t first_id=0;
    struct usteer_report_metadata bm=beacon_meta(11), lm={.present=1u<<REPORT_DIALOG_TOKEN};
    lm.value[REPORT_DIALOG_TOKEN]=1;
    for(unsigned int i=0;i<33;++i) {
        const uint8_t addr[6]={2,0,0,0,0,i+1};
        struct sta *sta=usteer_sta_get(addr,false);
        assert(sta);
        usteer_update_time();
        rows[i]=usteer_telemetry_add(sta,&ln->node,&ln->node,MEAS_SOURCE_BEACON,100,40,current_time,&bm);
        assert(rows[i]);
        assert(usteer_telemetry_add(sta,&ln->node,&ln->node,MEAS_SOURCE_LINK,99,40,current_time,&lm)==rows[i]);
        for(unsigned int j=0;j<MEAS_SOURCE_COUNT;++j) {
            assert(rows[i]->samples[j].present);
            assert(obs_daemon_downlink_read(rows[i],j,observer_now(),&cap)==(i<32));
            if(!i && !j) first_id=cap.capture_id;
        }
    }
    assert(first_id && obs_daemon_ready() &&
        obs_daemon_downlink_read(rows[0],MEAS_SOURCE_BEACON,observer_now(),&cap) &&
        cap.capture_id==first_id);
    usteer_measurement_report_del(rows[0]);
    assert(!obs_daemon_downlink_read(rows[32],MEAS_SOURCE_LINK,observer_now(),&cap)); /* no retry at read */
    usteer_update_time(); lm.value[REPORT_DIALOG_TOKEN]++;
    assert(usteer_telemetry_add(rows[32]->sta,&ln->node,&ln->node,MEAS_SOURCE_LINK,98,40,current_time,&lm)==rows[32]);
    assert(obs_daemon_downlink_read(rows[32],MEAS_SOURCE_LINK,observer_now(),&cap) &&
        cap.capture_id>first_id);
    puts("PASS actual 64 downlink slots retain valid provenance, overflow refuses only Observer and deletion permits new receipt");
    struct sta_info *si=usteer_sta_info_get(rows[32]->sta,&ln->node,NULL);
    assert(si); usteer_update_time(); usteer_sta_info_update(si,-65,true);
    struct obs_uplink_capture up;
    assert(obs_daemon_uplink_read(si,observer_now(),&up));
    assert(!usteer_config_apply(NULL,false,true));
    assert(obs_daemon_downlink_read(rows[32],MEAS_SOURCE_LINK,observer_now(),&cap) &&
        obs_daemon_uplink_read(si,observer_now(),&up));
    assert(!usteer_config_apply(NULL,false,false));
    assert(!obs_daemon_downlink_read(rows[32],MEAS_SOURCE_LINK,observer_now(),&cap) &&
        !obs_daemon_uplink_read(si,observer_now(),&up));
    /* Fill freed slots using new reports only, with no time advance beyond
     * the old records' TTL. */
    for(unsigned int i=1;i<33;++i) {
        struct sta *sta=rows[i]->sta;
        usteer_update_time(); bm.value[REPORT_START_TIME]++;
        assert(usteer_telemetry_add(sta,&ln->node,&ln->node,MEAS_SOURCE_BEACON,102,40,current_time,&bm)==rows[i]);
        assert(usteer_telemetry_add(sta,&ln->node,&ln->node,MEAS_SOURCE_LINK,101,40,current_time,&lm)==rows[i]);
        assert(obs_daemon_downlink_read(rows[i],MEAS_SOURCE_BEACON,observer_now(),&cap) &&
            obs_daemon_downlink_read(rows[i],MEAS_SOURCE_LINK,observer_now(),&cap));
    }
    puts("PASS actual accepted config clears private collection ledgers; validate-only retains and fresh captures refill capacity");
    usteer_free_node(ctx,ln);
    assert(avl_is_empty(&stations) && avl_is_empty(&local_nodes));
    obs_daemon_coverage_set(false); obs_daemon_stop();
}
/* Independent one-shot domains. Private broker, no real hostapd objects. */
static void ap_fault_case(struct ubus_context *ctx, const char *mode)
{
    assert(obs_daemon_start(71));
    obs_daemon_coverage_set(true);
    if (!strcmp(mode, "ap-oom")) {
        fail_next_ap_alloc = true;
        assert(!usteer_get_node(ctx, "hostapd.synthetic-oom"));
        assert(!fail_next_ap_alloc && failures == 1 && !obs_daemon_ready());
        assert(!obs_daemon_session() && avl_is_empty(&local_nodes));
        struct usteer_local_node *ln = usteer_get_node(ctx, "hostapd.synthetic-oom");
        assert(ln && !ln->node.observer_id && !obs_daemon_ready());
        usteer_free_node(ctx, ln);
        puts("PASS actual AP allocation failure blocks Observer, legacy retry remains available");
    } else if (!strcmp(mode, "ap-capacity")) {
        struct usteer_local_node *nodes[OBS_LIFE_AP_MAX + 1];
        char name[48];
        for (unsigned int i = 0; i <= OBS_LIFE_AP_MAX; ++i) {
            snprintf(name, sizeof(name), "hostapd.synthetic-ap-%u", i);
            nodes[i] = usteer_get_node(ctx, name);
            assert(nodes[i]);
            if (i < OBS_LIFE_AP_MAX)
                assert(obs_daemon_ready() && nodes[i]->node.observer_id);
        }
        assert(!obs_daemon_ready() && !nodes[OBS_LIFE_AP_MAX]->node.observer_id);
        for (unsigned int i = 0; i <= OBS_LIFE_AP_MAX; ++i)
            usteer_free_node(ctx, nodes[i]);
        puts("PASS actual 17th local AP blocks Observer without truncating legacy objects");
    } else {
        assert(!strcmp(mode, "ap-replacement"));
        const char *name = "hostapd.synthetic-replacement";
        /* Deliberately absent object IDs, exercising actual registration
         * branch and legacy state changes against the empty private broker.
         * This is not successful asynchronous hostapd object replacement. */
        usteer_register_node(ctx, name, UINT32_MAX);
        struct usteer_local_node *ln = usteer_get_node(ctx, name);
        assert(ln && obs_daemon_ready() && ln->obj_id == UINT32_MAX);
        uint64_t ap = ln->node.observer_id;
        assert(ap);
        usteer_register_node(ctx, name, UINT32_MAX);
        assert(obs_daemon_ready() && ln->node.observer_id == ap);
        usteer_register_node(ctx, name, UINT32_MAX-1);
        assert(!obs_daemon_ready() && !obs_daemon_session());
        assert(usteer_get_node(ctx, name) == ln && ln->obj_id == UINT32_MAX-1);
        usteer_free_node(ctx, ln);
        puts("PASS actual registration replacement branch blocks Observer, legacy object retained");
    }
    assert(avl_is_empty(&stations) && avl_is_empty(&local_nodes));
    obs_daemon_coverage_set(false);
    obs_daemon_stop();
    assert(!obs_daemon_start(72));
}
int main(int argc, char **argv)
{
    assert(argc == 2 || argc == 3);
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
    if (argc == 3) {
        if(!strcmp(argv[2],"downlink")) downlink_fixture(ctx);
        else if(!strcmp(argv[2],"downlink-capacity")) downlink_capacity_fixture(ctx);
        else ap_fault_case(ctx, argv[2]);
        ubus_free(ctx);
        ubus_ctx = NULL;
        blob_buf_free(&b);
        uloop_done();
        return 0;
    }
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
    struct obs_uplink_capture first_cap, cap;
    usteer_update_time();
    usteer_sta_info_update(si,-60,true);
    assert(obs_daemon_uplink_read(si,observer_now(),&first_cap));
    assert(first_cap.entry==id && first_cap.epoch==read_entry(id).epoch &&
        first_cap.legacy_epoch==si->association_epoch && first_cap.client==client &&
        first_cap.ap==ap && first_cap.signal==-60 && first_cap.collected_ms==si->uplink.collected_ms &&
        first_cap.receipt_ms>=first_cap.collected_ms &&
        first_cap.source==UPLINK_SOURCE_NL80211_AVG);
    usteer_sta_info_update(si,NO_SIGNAL,true);
    usteer_sta_info_update(si,-80,false); /* legacy ignores connected probe signal */
    assert(obs_daemon_uplink_read(si,observer_now(),&cap) && cap.capture_id==first_cap.capture_id &&
        cap.collected_ms==first_cap.collected_ms && cap.signal==-60);
    assert(!obs_daemon_uplink_read(si,first_cap.collected_ms+OBS_UPLINK_CAPTURE_TTL_MS,&cap));
    assert(!cap.capture_id);
    puts("PASS actual accepted uplink retains original binding; absent and ignored signals do not mint collection");
    /* Actual event-handler path, synthetic frequency and signal. Preserve
     * legacy acceptance even if the Observer cannot bind the frequency. */
    config.probe_steering=false; config.assoc_steering=false;
    si->signal=NO_SIGNAL;
    (void)usteer_handle_sta_event(&ln->node,si->sta->addr,EVENT_TYPE_PROBE,5745,-67);
    assert(si->uplink.signal_dbm==-67 && !obs_daemon_uplink_read(si,observer_now(),&cap));
    si->signal=NO_SIGNAL;
    (void)usteer_handle_sta_event(&ln->node,si->sta->addr,EVENT_TYPE_PROBE,2462,-68);
    assert(obs_daemon_uplink_read(si,observer_now(),&cap) &&
        cap.signal==-68 && cap.frequency==2462 && cap.source==UPLINK_SOURCE_AP_EVENT &&
        cap.capture_id>first_cap.capture_id);
    printf("PASS accepted event requires original matching frequency; capture bytes=%zu, fixed table bytes=%zu\n",
        sizeof(cap),sizeof(cap)*OBS_LIFE_ENTRY_MAX);
    struct usteer_node_handler collect_hook={.update_sta=collect_during_reconcile};
    list_add(&collect_hook.list,&node_handlers);
    run_rows(ln,1,false,false,true);
    list_del(&collect_hook.list);
    assert(collection_hook_seen && read_entry(id).epoch && si->uplink.signal_dbm==-61 &&
        !obs_daemon_uplink_read(si,observer_now(),&cap));
    puts("PASS accepted average during temporary reconciliation is not retroactively bound to settled epoch");
    usteer_update_time();
    usteer_sta_info_update(si,-62,true);
    assert(obs_daemon_uplink_read(si,observer_now(),&cap) && cap.capture_id>first_cap.capture_id);
    usteer_telemetry_context_changed(&ln->node);
    assert(!obs_daemon_uplink_read(si,observer_now(),&cap));
    run_rows(ln,1,false,false,true);
    assert(!obs_daemon_uplink_read(si,observer_now(),&cap)); /* no read-side binding */
    puts("PASS original accepted uplink capture cannot survive context gap or be restored by settlement");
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
