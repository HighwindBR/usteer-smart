/* SPDX-License-Identifier: GPL-2.0-only */
/* Actual pinned libubus DATA and terminal STATUS, private broker only. */
#include <stdio.h>
#include "../observer/discovery.h"
#include "../observer/continuity.h"
#include "../observer/r24_input.h"
#include "../observer/history.h"
#include "../observer/coordinator.h"
#include "../observer/startup_scope.h"
#include "observer_lease_boundary_fixture.h"
#include <unistd.h>
static bool lease_record(struct obs_completed_pool *, const struct obs_req_stage *,
    struct obs_completed_fence, uint64_t, const struct obs_life_entry *);
static void fixture_invalidate(struct obs_discovery *d, int line)
{
    fprintf(stderr, "discovery invalidate at local_node.c:%d active=%d count=%u\n", line, d->active, d->count);
    obs_discovery_invalidate(d);
}
#include <libubus.h>
static int fixture_lookup_ret;
static int fixture_lookup(struct ubus_context *ctx, const char *path,
    ubus_lookup_handler_t cb, void *priv)
{
    fixture_lookup_ret = ubus_lookup(ctx,path,cb,priv);
    return fixture_lookup_ret;
}
#define obs_discovery_invalidate(d) fixture_invalidate((d), __LINE__)
#define ubus_lookup(ctx,path,cb,priv) fixture_lookup((ctx),(path),(cb),(priv))
#define obs_completed_record lease_record
#include "../local_node.c"
#undef obs_completed_record
#undef ubus_lookup
#undef obs_discovery_invalidate
#include <assert.h>

/* Each synthetic AP has its own bounded deferred request. */
static struct { struct ubus_request_data req; bool held; } deferred[3];
static unsigned int server_slot(const struct ubus_object *obj)
{
    if(!strcmp(obj->name,"hostapd.synthetic-async")) return 0;
    if(!strcmp(obj->name,"hostapd.synthetic-topology-extra")) return 1;
    assert(!strcmp(obj->name,"hostapd.synthetic-topology-added"));
    return 2;
}
static int hold(struct ubus_context *ctx, struct ubus_object *obj,
    struct ubus_request_data *req, const char *method, struct blob_attr *msg)
{
    unsigned int slot=server_slot(obj);
    assert(!deferred[slot].held);
    ubus_defer_request(ctx,req,&deferred[slot].req);
    deferred[slot].held=true;
    return 0;
}
static int send_data(struct ubus_context *ctx, struct ubus_object *obj,
    struct ubus_request_data *req, const char *method, struct blob_attr *msg)
{
    struct blob_buf reply = {};
    unsigned int slot=server_slot(obj);
    assert(deferred[slot].held);
    assert(!blob_buf_init(&reply, 0));
    blobmsg_add_u32(&reply, "freq", 2462);
    if (strcmp(method, "bad_data")) {
        void *clients = blobmsg_open_table(&reply, "clients");
        if (strcmp(method, "empty_data")) {
            void *row = blobmsg_open_table(&reply, !strcmp(obj->name, "hostapd.synthetic-topology-extra") ?
                "02:00:00:00:00:02" : "02:00:00:00:00:01");
            blobmsg_add_u8(&reply, "assoc", true);
            blobmsg_close_table(&reply, row);
        }
        blobmsg_close_table(&reply, clients);
    }
    assert(!ubus_send_reply(ctx,&deferred[slot].req,reply.head));
    blob_buf_free(&reply);
    return 0;
}
static int finish(struct ubus_context *ctx, struct ubus_object *obj,
    struct ubus_request_data *req, const char *method, struct blob_attr *msg)
{
    unsigned int slot=server_slot(obj);
    assert(deferred[slot].held);
    ubus_complete_deferred_request(ctx,&deferred[slot].req,
        !strcmp(method,"finish_ok") ? 0 : UBUS_STATUS_UNKNOWN_ERROR);
    deferred[slot].held=false;
    return 0;
}
static struct ubus_object extra, added;
static int add_peer(struct ubus_context *ctx, struct ubus_object *obj,
    struct ubus_request_data *req, const char *method, struct blob_attr *msg)
{
    assert(!ubus_add_object(ctx, &added));
    return 0;
}
/* Test-only synthetic notification producer on the private broker. */
static int report_notify(struct ubus_context *ctx, struct ubus_object *obj,
    struct ubus_request_data *req, const char *method, struct blob_attr *msg)
{
    struct blob_buf reply={};
    bool beacon=!strncmp(method,"beacon_",7);
    bool second=!strcmp(method,"beacon_second");
    assert(!blob_buf_init(&reply,0));
    assert(!blobmsg_add_string(&reply,"address","02:00:00:00:00:01"));
    assert(!blobmsg_add_u16(&reply,"rcpi",second?101:100));
    if(strcmp(method,"link_missing"))
        assert(!blobmsg_add_u16(&reply,"rsni",40));
    if(beacon) {
        assert(!blobmsg_add_string(&reply,"bssid","02:00:00:00:01:02"));
        assert(!blobmsg_add_u16(&reply,"op-class",81));
        assert(!blobmsg_add_u16(&reply,"channel",11));
        assert(!blobmsg_add_u64(&reply,"start-time",second?22:11));
        assert(!blobmsg_add_u16(&reply,"duration",10));
        assert(!blobmsg_add_u16(&reply,"rep-mode",0));
    } else {
        assert(!blobmsg_add_u16(&reply,"dialog-token",
            !strcmp(method,"link_second")?2:1));
    }
    /* Do not synchronously wait on the client which invoked this fixture. */
    int ret=ubus_notify(ctx,obj,beacon?"beacon-report":"link-measurement-report",reply.head,-1);
    blob_buf_free(&reply);
    return ret;
}
static const struct ubus_method methods[] = {
    UBUS_METHOD_NOARG("get_clients", hold),
    UBUS_METHOD_NOARG("data", send_data),
    UBUS_METHOD_NOARG("bad_data", send_data),
    UBUS_METHOD_NOARG("empty_data", send_data),
    UBUS_METHOD_NOARG("finish_ok", finish),
    UBUS_METHOD_NOARG("finish_error", finish),
    UBUS_METHOD_NOARG("add_peer", add_peer),
    UBUS_METHOD_NOARG("beacon_first", report_notify),
    UBUS_METHOD_NOARG("beacon_second", report_notify),
    UBUS_METHOD_NOARG("link_first", report_notify),
    UBUS_METHOD_NOARG("link_second", report_notify),
    UBUS_METHOD_NOARG("link_missing", report_notify),
};
static struct ubus_object_type type = UBUS_OBJECT_TYPE("hostapd.synthetic-async", methods);
static struct ubus_object obj = {
    .name = "hostapd.synthetic-async", .type = &type,
    .methods = methods, .n_methods = ARRAY_SIZE(methods),
};
static struct ubus_object extra = {
    .name = "hostapd.synthetic-topology-extra", .type = &type,
    .methods = methods, .n_methods = ARRAY_SIZE(methods),
};
static struct ubus_object added = {
    .name = "hostapd.synthetic-topology-added", .type = &type,
    .methods = methods, .n_methods = ARRAY_SIZE(methods),
};
static void call(uint32_t id, const char *method)
{
    assert(!ubus_invoke(ubus_ctx, id, method, NULL, NULL, NULL, 2000));
}
static struct sta_info *entry(struct usteer_local_node *ln)
{
    const uint8_t mac[6] = {2,0,0,0,0,1};
    struct sta *sta = usteer_sta_get(mac, false);
    assert(sta);
    struct sta_info *si = usteer_sta_info_get(sta, &ln->node, NULL);
    assert(si);
    return si;
}
static uint64_t epoch(struct usteer_local_node *ln)
{
    struct obs_life_entry e;
    assert(obs_daemon_read(71, entry(ln)->observer_id, &e));
    return e.epoch;
}
static bool completed(struct usteer_local_node *ln, struct obs_completed_ap *out)
{
    return obs_completed_read(&observer_completed,observer_capture_fence(ln),observer_now(),out);
}
static void begin(struct usteer_local_node *ln)
{
    usteer_local_node_state_reset(ln);
    usteer_local_node_state_next(&ln->req_timer);
    assert(ln->req_state == REQ_CLIENTS);
}
static unsigned int delivered;
static bool report_waiting;
static int report_seen(struct ubus_context *ctx,struct ubus_object *obj,
    struct ubus_request_data *req,const char *method,struct blob_attr *msg)
{
    int ret=usteer_handle_event(ctx,obj,req,method,msg);
    if(!strcmp(method,"beacon-report") || !strcmp(method,"link-measurement-report")) {
        ++delivered;
        if(report_waiting) uloop_end();
    }
    return ret;
}
static void report_deadline(struct uloop_timeout *t) { uloop_end(); }
static void send_report(uint32_t peer,const char *method)
{
    unsigned int before=delivered;
    call(peer,method);
    if(delivered==before) {
        struct uloop_timeout limit={.cb=report_deadline};
        report_waiting=true;
        uloop_timeout_set(&limit,2000);
        uloop_run();
        uloop_timeout_cancel(&limit);
        report_waiting=false;
    }
    assert(delivered==before+1);
}
static void report_fixture(void)
{
    usteer_local_nodes_init(ubus_ctx);
    struct usteer_local_node *ln=avl_find_element(&local_nodes,obj.name,ln,node.avl);
    struct usteer_local_node *target=avl_find_element(&local_nodes,extra.name,target,node.avl);
    assert(ln && target && ln->observer_subscribed && target->observer_subscribed);
    uloop_timeout_cancel(&ln->update); uloop_timeout_cancel(&target->update);
    const uint8_t a[6]={2,0,0,0,1,1},bssid[6]={2,0,0,0,1,2};
    usteer_telemetry_context_changed(&ln->node);
    usteer_telemetry_context_changed(&target->node);
    memcpy(ln->node.bssid,a,6); memcpy(target->node.bssid,bssid,6);
    ln->node.freq=target->node.freq=2462;
    ln->ev.cb=report_seen; /* counts actual delivery, delegates unchanged */
    uint32_t peer=ln->obj_id;
    begin(ln); call(peer,"data"); call(peer,"finish_ok");
    struct sta_info *si=entry(ln);
    assert(epoch(ln));
    struct obs_downlink_capture first,next,link;
    send_report(peer,"beacon_first");
    struct usteer_measurement_report *mr=usteer_measurement_report_get(si->sta,&target->node,false);
    assert(mr && obs_daemon_downlink_read(mr,MEAS_SOURCE_BEACON,observer_now(),&first));
    assert(first.receiver==ln->node.observer_id && first.target==target->node.observer_id &&
        first.epoch==epoch(ln) && first.rcpi==100 && first.rsni==40 &&
        (first.quality_flags&QUALITY_CORRELATION));
    send_report(peer,"beacon_first");
    assert(obs_daemon_downlink_read(mr,MEAS_SOURCE_BEACON,observer_now(),&next) &&
        next.capture_id==first.capture_id && next.received_ms==first.received_ms &&
        (next.quality_flags&QUALITY_REPEAT));
    send_report(peer,"beacon_second");
    assert(obs_daemon_downlink_read(mr,MEAS_SOURCE_BEACON,observer_now(),&next) &&
        next.capture_id>first.capture_id && next.rcpi==101);
    first=next;
    send_report(peer,"beacon_first");
    assert(mr->displaced_repeat_count==1 &&
        obs_daemon_downlink_read(mr,MEAS_SOURCE_BEACON,observer_now(),&next) &&
        next.capture_id==first.capture_id && next.received_ms==first.received_ms);
    puts("PASS actual private ubus beacon notifications bind accepted receiver/target and preserve current/displaced repeats");
    send_report(peer,"link_first");
    struct usteer_measurement_report *lr=usteer_measurement_report_get(si->sta,&ln->node,false);
    assert(lr && obs_daemon_downlink_read(lr,MEAS_SOURCE_LINK,observer_now(),&link));
    assert(link.receiver==link.target && link.capture_id>first.capture_id);
    send_report(peer,"link_missing");
    assert(obs_daemon_downlink_read(lr,MEAS_SOURCE_LINK,observer_now(),&next) &&
        next.capture_id==link.capture_id && next.received_ms==link.received_ms);
    puts("PASS actual private ubus link notification binds original receipt; missing required field cannot renew");
    struct obs_r24_observation ob;
    struct obs_normalized norm;
    static struct obs_history history;
    assert(obs_history_begin(&history,71,1,observer_now())==OBS_H_OK);
    assert(obs_daemon_downlink_observation(lr,MEAS_SOURCE_LINK,observer_now(),&ob));
    norm=obs_normalize(&ob.input);
    assert(ob.capture_id==link.capture_id && ob.input.collected_ms==link.received_ms &&
        ob.input.observed.epoch==link.epoch && ob.input.current.epoch==link.epoch &&
        !ob.input.observed.local_scope && !ob.input.current.local_scope &&
        !ob.input.replay_verified && !ob.input.rf_time_present && !ob.input.rf_id &&
        !norm.descriptive && !norm.independent_rf && (norm.reasons&OBS_CONTEXT) &&
        (norm.report_quality_flags&QUALITY_CORRELATION));
    assert(obs_history_ingest(&history,1,ob.capture_id,&ob.input)==OBS_H_INVALID);
    usteer_update_time(); usteer_sta_info_update(si,-65,true);
    struct obs_uplink_capture up;
    assert(obs_daemon_uplink_read(si,observer_now(),&up) &&
        obs_daemon_uplink_observation(si,observer_now(),&ob));
    norm=obs_normalize(&ob.input);
    assert(ob.capture_id==up.capture_id && ob.input.collected_ms==up.collected_ms &&
        ob.input.observed.epoch==up.epoch && !ob.input.observed.local_scope &&
        !ob.input.current.local_scope && !ob.input.replay_verified &&
        !ob.input.rf_time_present && !ob.input.rf_id && !norm.descriptive &&
        !norm.independent_rf && (norm.reasons&OBS_CONTEXT));
    assert(obs_history_ingest(&history,1,ob.capture_id,&ob.input)==OBS_H_INVALID);
    puts("PASS actual private collection bridge preserves identity and quality without scope/RF or history credit");
    begin(ln); call(peer,"data");
    assert(epoch(ln)==link.epoch && si->connected==STA_CONNECTED);
    send_report(peer,"link_second");
    assert(lr->samples[MEAS_SOURCE_LINK].metadata.value[REPORT_DIALOG_TOKEN]==2 &&
        !obs_daemon_downlink_read(lr,MEAS_SOURCE_LINK,observer_now(),&next));
    assert(!obs_daemon_downlink_observation(lr,MEAS_SOURCE_LINK,observer_now(),&ob) &&
        !ob.capture_id && !ob.input.present);
    assert(!obs_daemon_uplink_observation(si,observer_now(),&ob) &&
        !ob.capture_id && !ob.input.present);
    call(peer,"finish_ok");
    assert(!obs_daemon_downlink_read(lr,MEAS_SOURCE_LINK,observer_now(),&next));
    send_report(peer,"link_first");
    assert(obs_daemon_downlink_read(lr,MEAS_SOURCE_LINK,observer_now(),&next) &&
        next.capture_id>link.capture_id);
    puts("PASS actual wire report during pending DATA cannot acquire binding on later STATUS");
    usteer_free_node(ubus_ctx,target); usteer_free_node(ubus_ctx,ln);
    assert(avl_is_empty(&local_nodes) && avl_is_empty(&stations));
}
/* Deliberately separate synthetic authority: real lifetime transitions
 * trigger revocation only. No live input is allowed to grant scope or RF. */
static struct obs_coordinator boundary_coord;
static uint64_t boundary_session=100;
static unsigned int boundary_calls;
static bool boundary_armed;
void obs_fixture_boundary(void);
void obs_fixture_boundary(void)
{
    if(!boundary_armed) return;
    boundary_armed=false;
    ++boundary_calls;
    uint64_t g=boundary_coord.registry.generation;
    assert(obs_coord_invalidate(&boundary_coord,boundary_session,g,
        boundary_coord.core.last_now+1)==OBS_REG_CHANGED);
    assert(boundary_coord.registry.generation==g+1 &&
        !boundary_coord.registry.ready && !boundary_coord.core.history.used &&
        !boundary_coord.core.snapshot.snapshot.ready);
    for(unsigned int i=0;i<OBS_REG_CLIENT_MAX;++i)
        assert(!boundary_coord.core.decisions[i].bound && !boundary_coord.core.evaluated[i].association_key &&
            !boundary_coord.core.evaluated_horizon[i].validity_ms);
}
static void seed_boundary(struct usteer_local_node *ln,struct usteer_local_node *target)
{
    struct sta_info *si=entry(ln);
    struct obs_life_entry e;
    assert(obs_daemon_read(71,si->observer_id,&e) && e.epoch);
    assert(!boundary_armed);
    memset(&boundary_coord,0,sizeof(boundary_coord));
    ++boundary_session; /* new independent synthetic replay session */
    assert(obs_coord_init(&boundary_coord,boundary_session,0)==OBS_REG_OK);
    struct obs_ap receiver={ln->node.observer_id,ln->node.telemetry_context,2462};
    /* The transport-loss fixture has one real local AP. In that case
     * the alternative is entirely synthetic, never inserted in the daemon. */
    struct obs_ap alternative=target?
        (struct obs_ap){target->node.observer_id,target->node.telemetry_context,5745}:
        (struct obs_ap){UINT64_MAX,1,5745};
    struct obs_census c={.session=boundary_session,.generation=1,.topology_complete=true,
        .ap_count=2,.client_count=1,
        .aps={{.ap=receiver,.scope_id=12,.associated=1,.settled=true,.complete=true},
              {.ap=alternative,.scope_id=12,.settled=true,.complete=true}},
        .clients={{.client=e.client,.entry_lifetime=e.id,.epoch=e.epoch,.receiver=receiver}}};
    struct obs_inventory v={
        .current={.session=boundary_session,.client=e.client,.lifecycle=e.id,.epoch=e.epoch,
            .receiver=receiver,.target=receiver,.settled=true,.associated=true,.local_scope=true},
        .generation=2,.ttl_ms=5000,.scope_id=12,.comparison_domain=11,.complete=true,.count=1,
        .rows={{.ap=alternative,.scope_id=12,.comparison_domain=11,
            .local=OBS_FACT_YES,.capable=OBS_FACT_YES,
            .capacity={.source=OBS_CAP_BOUND_REPLAY,.ap=alternative,.generation=2,
                .scope_id=12,.ttl_ms=5000,.admission_limit=16,
                .busy_permille=200,.count_known=true,.busy_known=true}}}};
    struct obs_decision result;
    for(uint64_t id=1;id<=5;++id) {
        uint64_t now=id*2000;
        c.generation=boundary_coord.registry.generation;
        c.now_ms=c.topology_ms=now; c.topology_id=id;
        for(unsigned int j=0;j<c.ap_count;++j) {
            c.aps[j].captured_ms=now; c.aps[j].capture_id=id;
        }
        assert(obs_coord_commit(&boundary_coord,&c)==(id==1?OBS_REG_CHANGED:OBS_REG_OK));
        struct obs_input x={.observed=v.current,.current=v.current,.source=OBS_DOWNLINK_BEACON,
            .now_ms=now,.collected_ms=now,.collection_ttl_ms=30000,.rf_ms=now,.rf_ttl_ms=30000,
            .rf_id=id,.present=true,.collection_time_present=true,.replay_verified=true,
            .rf_time_present=true,.rcpi=60,.rsni=40,.rcpi_present=true,.rsni_present=true,
            .compatible_report=true};
        assert(obs_coord_ingest(&boundary_coord,2,id,&x)==OBS_H_OK);
        x.current.target=x.observed.target=alternative; x.rcpi=76;
        assert(obs_coord_ingest(&boundary_coord,2,id,&x)==OBS_H_OK);
        v.now_ms=v.captured_ms=v.rows[0].capacity.observed_ms=now;
        assert(obs_coord_evaluate(&boundary_coord,&v,&result)==OBS_REG_OK);
        assert(obs_coord_publish(&boundary_coord,boundary_session,2,now)==OBS_SNAP_OK);
    }
    assert(result.status==OBS_DEC_WOULD_CONSIDER &&
        boundary_coord.core.history.used==2 && boundary_coord.core.snapshot.snapshot.ready);
    boundary_armed=true;
}
static void boundary_erased(unsigned int before)
{
    struct obs_page_request q={0};
    struct obs_page page;
    assert(!boundary_armed && boundary_calls==before+1);
    assert(obs_coord_read(&boundary_coord,&q,boundary_coord.core.last_now,true,&page)==OBS_SNAP_UNAVAILABLE);
    assert(!page.count && !page.instance);
}
static void boundary_fixture(void)
{
    usteer_local_nodes_init(ubus_ctx);
    struct usteer_local_node *ln=avl_find_element(&local_nodes,obj.name,ln,node.avl);
    struct usteer_local_node *target=avl_find_element(&local_nodes,extra.name,target,node.avl);
    assert(ln && target);
    uloop_timeout_cancel(&ln->update); uloop_timeout_cancel(&target->update);
    ln->node.freq=2462; target->node.freq=5745;
    usteer_telemetry_context_changed(&ln->node);
    usteer_telemetry_context_changed(&target->node);
    uint32_t peer=ln->obj_id;
    begin(ln); call(peer,"data"); call(peer,"finish_ok");
    /* Stable prior AP capture, then actual get_clients start with no
     * intervening DATA or STATUS. The lease must be revoked NOW. */
    struct obs_completed_ap pending_cap;
    assert(completed(ln,&pending_cap));
    uint64_t old_epoch=epoch(ln), old_revision=obs_daemon_revision();
    obs_test_lease_seed();
    struct obs_runtime_state before_owner,after_owner;
    assert(obs_daemon_owner_state(71,&before_owner));
    begin(ln);
    assert(obs_daemon_owner_state(71,&after_owner) && after_owner.phase==OBS_RUNTIME_WAIT_AUTHORITY &&
        after_owner.serial==before_owner.serial+1);
    assert(!completed(ln,&pending_cap) && epoch(ln)==old_epoch &&
        obs_daemon_revision()==old_revision);
    obs_test_lease_check(OBS_DAEMON_BOUNDARY_PENDING,ln->node.observer_id,false,true);
    puts("PASS actual get_clients pending drops prior capture and revokes both synthetic lease domains before DATA without epoch churn");
    call(peer,"data"); call(peer,"finish_ok");
    assert(epoch(ln)==old_epoch);
    assert(obs_daemon_owner_state(71,&after_owner) && after_owner.phase==OBS_RUNTIME_WAIT_AUTHORITY);
    puts("PASS real runtime owner observes pending before DATA and remains without authority after success");
    seed_boundary(ln,target);
    obs_test_lease_seed();
    unsigned int before=boundary_calls;
    usteer_sta_disconnected(entry(ln));
    boundary_erased(before);
    obs_test_lease_check(OBS_DAEMON_BOUNDARY_REVOKE,0,false,true);
    puts("PASS actual association revision revokes qualified lease owner");
    puts("PASS fixture actual disconnect revision synchronously revokes qualified synthetic coordinator");
    begin(ln); call(peer,"data"); call(peer,"finish_ok");
    seed_boundary(ln,target); before=boundary_calls;
    usteer_telemetry_context_changed(&target->node);
    boundary_erased(before);
    puts("PASS fixture actual cross-AP context gap synchronously revokes synthetic coordinator");
    begin(ln); call(peer,"data"); call(peer,"finish_ok");
    seed_boundary(ln,target); before=boundary_calls;
    begin(ln); call(peer,"bad_data"); call(peer,"finish_ok");
    boundary_erased(before);
    puts("PASS fixture actual malformed DATA/STATUS boundary revokes synthetic coordinator");
    begin(ln); call(peer,"data"); call(peer,"finish_ok");
    seed_boundary(ln,target); before=boundary_calls;
    obs_test_lease_seed();
    assert(obs_daemon_owner_state(71,&before_owner));
    assert(!usteer_config_apply(NULL,false,true));
    assert(obs_daemon_owner_state(71,&after_owner) && !memcmp(&before_owner,&after_owner,sizeof(before_owner)));
    obs_test_lease_assert_live();
    assert(boundary_armed && boundary_calls==before && boundary_coord.core.snapshot.snapshot.ready);
    assert(!usteer_config_apply(NULL,false,false));
    assert(obs_daemon_owner_state(71,&after_owner) && after_owner.serial>before_owner.serial && after_owner.phase==OBS_RUNTIME_WAIT_AUTHORITY);
    puts("PASS real runtime owner validate-only unchanged and accepted config fenced");
    boundary_erased(before);
    obs_test_lease_check(OBS_DAEMON_BOUNDARY_REVOKE,0,false,true);
    puts("PASS actual validate-only preserves lease state; accepted configuration revokes both domains");
    puts("PASS fixture actual accepted config revokes synthetic coordinator, validate-only preserves");
    begin(ln); call(peer,"data"); call(peer,"finish_ok");
    seed_boundary(ln,target); before=boundary_calls;
    usteer_free_node(ubus_ctx,target);
    boundary_erased(before);
    puts("PASS fixture actual AP removal revokes synthetic coordinator");
    usteer_free_node(ubus_ctx,ln);
    assert(avl_is_empty(&local_nodes) && avl_is_empty(&stations));
}
static void terminal_boundary_fixture(bool fault)
{
    usteer_local_nodes_init(ubus_ctx);
    struct usteer_local_node *a=avl_find_element(&local_nodes,obj.name,a,node.avl);
    struct usteer_local_node *target=avl_find_element(&local_nodes,extra.name,target,node.avl);
    assert(a && target);
    uloop_timeout_cancel(&a->update); uloop_timeout_cancel(&target->update);
    a->node.freq=2462; target->node.freq=5745;
    usteer_telemetry_context_changed(&a->node);
    usteer_telemetry_context_changed(&target->node);
    begin(a); call(a->obj_id,"data"); call(a->obj_id,"finish_ok");
    seed_boundary(a,target);
    obs_test_lease_seed();
    unsigned int before=boundary_calls;
    if(fault) obs_daemon_fault(); else obs_daemon_stop();
    boundary_erased(before);
    obs_test_lease_check(OBS_DAEMON_BOUNDARY_TERMINAL,0,true,true);
    puts(fault?"PASS actual daemon fault terminally clears lease owner":
        "PASS actual daemon stop terminally clears lease owner");
    assert(!obs_daemon_ready() && !obs_daemon_session() && !obs_daemon_revision());
    struct obs_completed_ap cap;
    assert(!completed(a,&cap));
    assert(!obs_daemon_start(72));
    puts(fault?"PASS fixture terminal fault revokes qualified synthetic coordinator":
        "PASS fixture stop revokes qualified synthetic coordinator");
    usteer_free_node(ubus_ctx,target); usteer_free_node(ubus_ctx,a);
    assert(avl_is_empty(&local_nodes) && avl_is_empty(&stations));
}
static bool added_seen;
static void new_node_seen(struct usteer_node *node)
{
    if (!strcmp(usteer_node_name(node), added.name)) {
        added_seen = true;
        uloop_end();
    }
}
static void topology_fixture(bool empty, const char *socket)
{
    usteer_local_nodes_init(ubus_ctx);
    struct obs_discovery captured;
    bool available = obs_discovery_read(&observer_discovery,71,usteer_policy_config_generation,
        observer_now(),&captured);
    if (empty) {
        assert(avl_is_empty(&local_nodes));
        fprintf(stderr,"empty lookup terminal status=%d; discovery available=%d\n",fixture_lookup_ret,available);
        /* A NOT_FOUND terminal is not a successful empty census. */
        if (fixture_lookup_ret == UBUS_STATUS_NOT_FOUND) {
            assert(!available && !observer_discovery.valid && !observer_discovery.count);
            puts("PASS actual empty wildcard NOT_FOUND cannot become authoritative empty discovery");
        } else {
            assert(!fixture_lookup_ret && available && !captured.count);
            puts("PASS actual successful empty broker enumeration has bounded discovery evidence");
        }
        return;
    }
    assert(!fixture_lookup_ret && available && captured.count==2);
    uint32_t id;
    assert(!ubus_lookup_id(ubus_ctx,obj.name,&id));
    struct usteer_node *node;
    unsigned int n = 0;
    for_each_local_node(node) {
        struct usteer_local_node *ln = container_of(node,struct usteer_local_node,node);
        uloop_timeout_cancel(&ln->update);
        bool found = false;
        for (unsigned int i=0; i<captured.count; ++i)
            if (captured.members[i].ap == node->observer_id &&
                captured.members[i].peer == ln->obj_id)
                found = true;
        assert(found);
        ++n;
    }
    assert(n == 2);
    assert(obs_daemon_scope_mapped() && observer_mapping.count==2);
    assert(observer_mapping.members[0].peer==id);
    puts("PASS actual expected scope maps two subscribed APs independent of enumeration order");
    struct usteer_node_handler hook = { .init_node = new_node_seen };
    list_add(&hook.list, &node_handlers);
    /* Issue the synthetic control from a separate connection. The actual
     * observer connection must receive the broker event asynchronously,
     * not incidentally dispatch it in the control RPC's sync stack. */
    struct ubus_context *control=ubus_connect(socket);
    assert(control);
    assert(!ubus_invoke(control,id,"add_peer",NULL,NULL,NULL,2000));
    ubus_free(control);
    uint64_t start=observer_now();
    for (unsigned int i=0; !added_seen && i<100 &&
         observer_now()-start<2000; ++i)
        uloop_run_timeout(20);
    fprintf(stderr,"object-add fixture seen=%d valid=%d bad=%d\n",
        added_seen,observer_discovery.valid,observer_discovery.bad);
    assert(added_seen);
    assert(!obs_discovery_read(&observer_discovery,71,usteer_policy_config_generation,
        observer_now(),&captured));
    assert(!observer_discovery.valid && observer_discovery.bad);
    assert(!obs_daemon_scope_mapped() && observer_mapping.blocked);
    puts("PASS actual unexpected AP event terminally revokes configured mapping");
    list_del(&hook.list);
    n = 0;
    while (!avl_is_empty(&local_nodes)) {
        struct usteer_local_node *ln = avl_first_element(&local_nodes, ln, node.avl);
        usteer_free_node(ubus_ctx,ln);
        ++n;
    }
    assert(n == 3);
    puts("PASS actual two-AP discovery and real object-add event revoke evidence without truncating legacy membership");
}
/* Explicit fixture configuration, independent of successful enumeration.
 * This is NOT a production authority or proof of ACL/event completeness. */
static const char *const expected_names[]={"hostapd.synthetic-async",
    "hostapd.synthetic-topology-extra"};
static struct obs_continuity lease;
static bool lease_enabled;
static enum obs_continuity_status lease_status;
static unsigned int lease_events;
static bool lease_current(struct obs_closed_scope *c)
{
    memset(c,0,sizeof(*c));
    c->session=obs_daemon_session(); c->config=usteer_policy_config_generation;
    c->gap=obs_daemon_gap_token(); c->revision=obs_daemon_revision();
    c->topology_id=observer_discovery.serial; c->topology_ms=observer_discovery.captured_ms;
    c->count=ARRAY_SIZE(expected_names);
    c->authoritative=c->continuous=true; /* controlled synthetic authority only */
    for(unsigned int i=0;i<c->count;++i) {
        struct usteer_local_node *ln=avl_find_element(&local_nodes,expected_names[i],ln,node.avl);
        if(!ln) return false;
        c->members[i]=(struct obs_scope_member){.fence=observer_capture_fence(ln),.scope_id=42};
    }
    return true;
}
static bool lease_record(struct obs_completed_pool *p,const struct obs_req_stage *stage,
    struct obs_completed_fence f,uint64_t now,const struct obs_life_entry *rows)
{
    bool ok=obs_completed_record(p,stage,f,now,rows);
    if(ok && lease_enabled) {
        struct obs_closed_scope c;
        assert(lease_current(&c));
        lease_status=obs_continuity_observe(&lease,&observer_discovery,p,&c,42,p->serial,now);
        ++lease_events;
    }
    return ok;
}
static const struct obs_req_stage *pending_stage(struct usteer_local_node *ln)
{
    for(unsigned int i=0;i<OBS_LIFE_AP_MAX;++i)
        if(observer_requests.slots[i].ticket &&
           observer_requests.slots[i].binding.ap==ln->node.observer_id)
            return &observer_requests.slots[i];
    return NULL;
}
static void collect_one(struct usteer_local_node *ln)
{
    begin(ln); call(ln->obj_id,"data"); call(ln->obj_id,"finish_ok");
    uloop_timeout_cancel(&ln->req_timer);
}
static void overlap_fixture(void)
{
    usteer_local_nodes_init(ubus_ctx);
    struct usteer_local_node *a=avl_find_element(&local_nodes,obj.name,a,node.avl);
    struct usteer_local_node *bnode=avl_find_element(&local_nodes,extra.name,bnode,node.avl);
    assert(a && bnode && a!=bnode);
    uloop_timeout_cancel(&a->update); uloop_timeout_cancel(&bnode->update);
    a->node.freq=bnode->node.freq=2462;
    usteer_telemetry_context_changed(&a->node);
    usteer_telemetry_context_changed(&bnode->node);
    struct obs_completed_ap ca,cb;
    /* Cold overlap: a new entry on B advances global revision after A DATA.
     * Neither terminal may authorize a census across that revision/gap. */
    begin(a); begin(bnode);
    assert(pending_stage(a) && pending_stage(bnode) &&
        pending_stage(a)->ticket!=pending_stage(bnode)->ticket);
    call(a->obj_id,"data");
    uint64_t staged_a=pending_stage(a)->revision;
    assert(staged_a && pending_stage(a)->staged);
    call(bnode->obj_id,"data");
    assert(pending_stage(bnode)->staged && obs_daemon_revision()>staged_a);
    uint64_t serial=observer_completed.serial;
    call(a->obj_id,"finish_ok"); call(bnode->obj_id,"finish_ok");
    assert(!pending_stage(a) && !pending_stage(bnode));
    assert(!completed(a,&ca) && !completed(bnode,&cb) &&
        observer_completed.serial==serial && a->node.n_assoc==1 && bnode->node.n_assoc==1);
    puts("PASS overlapping cold DATA revision change refuses both terminal captures without legacy count loss");
    collect_one(a); collect_one(bnode); collect_one(a);
    assert(completed(a,&ca) && completed(bnode,&cb));
    uint64_t a_epoch=ca.rows[0].epoch,b_epoch=cb.rows[0].epoch;
    uint64_t a_id=ca.capture_id,b_id=cb.capture_id,rev=obs_daemon_revision();
    /* Stable overlap: terminal completion order is independent of DATA order. */
    begin(a); begin(bnode);
    assert(!completed(a,&ca) && !completed(bnode,&cb));
    call(a->obj_id,"data"); call(bnode->obj_id,"data");
    assert(pending_stage(a)->staged && pending_stage(bnode)->staged);
    uint64_t at=pending_stage(a)->captured_ms,bt=pending_stage(bnode)->captured_ms;
    assert(at && bt && !obs_daemon_collection_ready(a->node.observer_id) &&
        !obs_daemon_collection_ready(bnode->node.observer_id));
    call(bnode->obj_id,"finish_ok");
    assert(completed(bnode,&cb) && cb.capture_id>b_id && cb.captured_ms==bt &&
        cb.rows[0].epoch==b_epoch && !completed(a,&ca) &&
        obs_daemon_collection_ready(bnode->node.observer_id) &&
        !obs_daemon_collection_ready(a->node.observer_id));
    b_id=cb.capture_id;
    call(a->obj_id,"finish_ok");
    assert(completed(a,&ca) && ca.capture_id>a_id && ca.captured_ms==at &&
        ca.rows[0].epoch==a_epoch && completed(bnode,&cb) && cb.capture_id==b_id &&
        obs_daemon_revision()==rev);
    puts("PASS overlapping stable AP requests complete out of order with original receipts and independent readiness");
    /* An abort is a global continuity gap, not a proof of an unaffected
     * association. The other pending stage must not survive that gap. */
    begin(a); begin(bnode);
    call(a->obj_id,"data"); call(bnode->obj_id,"data");
    serial=observer_completed.serial;
    uint64_t gap=obs_daemon_gap_token();
    usteer_local_node_state_reset(a);
    assert(obs_daemon_gap_token()>gap && !pending_stage(a));
    call(a->obj_id,"data"); call(a->obj_id,"finish_ok");
    call(bnode->obj_id,"finish_ok");
    assert(!pending_stage(bnode) && !completed(a,&ca) && !completed(bnode,&cb) &&
        observer_completed.serial==serial);
    collect_one(a); collect_one(bnode); collect_one(a);
    assert(completed(a,&ca) && completed(bnode,&cb) &&
        ca.rows[0].epoch>a_epoch && cb.rows[0].epoch>b_epoch);
    puts("PASS overlapping abort and late wire response fence other staged AP; fresh rounds recover with new epochs");
    usteer_free_node(ubus_ctx,bnode); usteer_free_node(ubus_ctx,a);
    assert(avl_is_empty(&local_nodes) && avl_is_empty(&stations));
}
static void capture_both(void)
{
    usteer_local_nodes_init(ubus_ctx);
    struct usteer_local_node *a=avl_find_element(&local_nodes,obj.name,a,node.avl);
    struct usteer_local_node *bnode=avl_find_element(&local_nodes,extra.name,bnode,node.avl);
    assert(a && bnode && a!=bnode);
    uloop_timeout_cancel(&a->update);
    uloop_timeout_cancel(&bnode->update);
    a->node.freq=2462; bnode->node.freq=2462;
    usteer_telemetry_context_changed(&a->node);
    usteer_telemetry_context_changed(&bnode->node);
    struct obs_completed_ap ca, cb;
    struct obs_closed_scope current;
    assert(lease_current(&current));
    struct obs_continuity_authority authority={.session=current.session,.config=current.config,
        .gap=current.gap,.scope_token=42,.count=current.count,.verified=true,.event_continuity=true};
    for(unsigned int i=0;i<current.count;++i)
        authority.members[i]=(struct obs_continuity_member){.ap=current.members[i].fence.ap,
            .peer=current.members[i].fence.peer,.scope_id=42};
    assert(obs_continuity_bind(&lease,&authority,&observer_discovery,observer_now()));
    lease_enabled=true;
    begin(a); call(a->obj_id,"data"); call(a->obj_id,"finish_ok");
    assert(completed(a,&ca) && ca.count==1);
    uint64_t old_capture=ca.capture_id, old_epoch=ca.rows[0].epoch;
    begin(bnode); call(bnode->obj_id,"data"); call(bnode->obj_id,"finish_ok");
    assert(completed(bnode,&cb) && cb.count==1);
    assert(!completed(a,&ca)); /* another AP created a new association */
    uint64_t b_capture=cb.capture_id, b_epoch=cb.rows[0].epoch;
    begin(a); call(a->obj_id,"data"); call(a->obj_id,"finish_ok");
    assert(completed(a,&ca) && ca.count==1 && ca.capture_id>old_capture &&
        ca.rows[0].epoch==old_epoch);
    assert(completed(bnode,&cb) && cb.capture_id==b_capture &&
        cb.rows[0].epoch==b_epoch && cb.rows[0].client!=ca.rows[0].client);
    uint64_t skew=ca.captured_ms>=cb.captured_ms ?
        ca.captured_ms-cb.captured_ms : cb.captured_ms-ca.captured_ms;
    fprintf(stderr,"two-AP capture skew=%llu ms (native synthetic traffic)\n",(unsigned long long)skew);
    assert(skew<=1000);
    puts("PASS real two-AP sequential capture converges after initial revision churn; distinct clients and original tokens");
    begin(a);
    assert(!completed(a,&ca) && completed(bnode,&cb));
    call(a->obj_id,"data"); call(a->obj_id,"finish_ok");
    assert(completed(a,&ca) && completed(bnode,&cb) && cb.capture_id==b_capture);
    puts("PASS real pending AP capture does not refresh or erase unrelated stable capture");
    assert(lease_events==4 && lease.ready && lease.serial==1);
    struct obs_continuity_record proof;
    /* All-new round: two actual terminal callbacks, no read-side renewal.
     * Wait in the fixture only, not in the daemon. */
    uloop_timeout_cancel(&a->req_timer); uloop_timeout_cancel(&bnode->req_timer);
    usleep(2800000);
    begin(bnode); call(bnode->obj_id,"data"); call(bnode->obj_id,"finish_ok");
    begin(a); call(a->obj_id,"data"); call(a->obj_id,"finish_ok");
    assert(lease.serial==2 && lease_status==OBS_CONT_OK);
    uloop_timeout_cancel(&a->req_timer); uloop_timeout_cancel(&bnode->req_timer);
    usleep(2800000);
    begin(bnode); call(bnode->obj_id,"data"); call(bnode->obj_id,"finish_ok");
    begin(a); call(a->obj_id,"data"); call(a->obj_id,"finish_ok");
    assert(lease.serial==3 && lease_status==OBS_CONT_OK && lease_events==8);
    assert(lease_current(&current));
    uint64_t now=observer_now();
    assert(!obs_discovery_read(&observer_discovery,current.session,current.config,now,
        &(struct obs_discovery){0}));
    assert(obs_continuity_read(&lease,&observer_discovery,&observer_completed,&current,42,now,&proof));
    assert(proof.discovery_ms==observer_discovery.captured_ms && proof.lease_id==3 &&
        proof.validated_ms>proof.discovery_ms);
    puts("PASS actual terminal callbacks renew separate fixture lease beyond original discovery TTL");
    lease_enabled=false;
    usteer_free_node(ubus_ctx,a);
    assert(!completed(bnode,&cb)); /* global continuity fence */
    assert(!lease_current(&current));
    assert(!obs_continuity_read(&lease,&observer_discovery,&observer_completed,&current,42,observer_now(),&proof));
    usteer_free_node(ubus_ctx,bnode);
    assert(avl_is_empty(&stations) && avl_is_empty(&local_nodes));
}
static bool transport_loss_seen, pending_flush_seen;
static uint64_t before_flush_serial,before_flush_ap;
static unsigned int before_flush_boundary;
static void pending_flush(struct ubus_request *req,int ret)
{
    /* Observe the actual pinned libubus error callback before its
     * connection_lost hook. Never change the callback's return/status. */
    assert(ret!=0 && !transport_loss_seen && obs_daemon_ready());
    struct usteer_local_node *ln=container_of(req,struct usteer_local_node,req);
    assert(ln->req_state==REQ_CLIENTS);
    usteer_local_node_req_cb(req,ret);
    struct obs_completed_ap cap;
    assert(!completed(ln,&cap) && !epoch(ln));
    assert(observer_completed.serial==before_flush_serial);
    assert(!obs_req_cancel(&observer_requests,ln->node.observer_id));
    assert(observer_mapping.blocked && !observer_mapping.bound && !obs_daemon_scope_mapped());
    boundary_erased(before_flush_boundary);
    obs_test_lease_check(OBS_DAEMON_BOUNDARY_PENDING,before_flush_ap,false,false);
    pending_flush_seen=true;
    puts("PASS actual pending EOF flush error revokes mapping and epoch without minting capture before loss callback");
    puts("PASS actual pending EOF revokes qualified synthetic coordinator inside terminal error callback");
}
static void previous_loss(struct ubus_context *ctx)
{
    (void)ctx;
    assert(!obs_daemon_ready() && !obs_daemon_session() &&
        !obs_daemon_revision() && !obs_daemon_gap_token());
    fprintf(stderr,"transport loss state request_blocked=%d completed_blocked=%d discovery_valid=%d discovery_bad=%d coverage_enabled=%d\n",
        observer_requests.blocked,observer_completed.blocked,observer_discovery.valid,
        observer_discovery.bad,observer_coverage.enabled);
    assert(observer_requests.blocked && observer_completed.blocked &&
        !observer_discovery.valid && observer_discovery.bad &&
        !observer_coverage.enabled);
    for (unsigned int i=0;i<OBS_LIFE_AP_MAX;++i) {
        assert(!observer_requests.slots[i].ticket);
        assert(!observer_completed.slots[i].valid);
    }
    assert(!obs_daemon_start(72));
    struct obs_runtime_state runtime;
    assert(obs_daemon_owner_state(71,&runtime) && runtime.phase==OBS_RUNTIME_TERMINAL);
    puts("PASS real runtime owner terminal before delegated broker loss callback");
    assert(pending_flush_seen && observer_mapping.blocked && !observer_mapping.bound);
    boundary_erased(before_flush_boundary);
    obs_test_lease_check(OBS_DAEMON_BOUNDARY_PENDING,before_flush_ap,true,true);
    puts("PASS actual broker EOF terminally stops previously revoked lease owner before delegated loss callback");
    transport_loss_seen=true;
    uloop_end(); /* fixture's original legacy-equivalent loss callback */
}
static void transport_fixture(void)
{
    ubus_ctx->connection_lost=previous_loss;
    assert(obs_daemon_transport_attach(ubus_ctx));
    assert(!obs_daemon_transport_attach(ubus_ctx)); /* no double chain */
    usteer_local_nodes_init(ubus_ctx);
    struct usteer_local_node *ln=avl_find_element(&local_nodes,obj.name,ln,node.avl);
    assert(ln && obs_daemon_scope_mapped());
    uloop_timeout_cancel(&ln->update);
    /* Isolate the pending-EOF boundary from startup frequency discovery.
     * Test-only context setup; separate startup test uses real first DATA. */
    ln->node.freq=2462;
    begin(ln); call(ln->obj_id,"data"); call(ln->obj_id,"finish_ok");
    struct obs_completed_ap cap;
    assert(completed(ln,&cap) && cap.count==1 && epoch(ln) && obs_daemon_scope_mapped());
    before_flush_serial=observer_completed.serial;
    seed_boundary(ln,NULL);
    obs_test_lease_seed();
    before_flush_ap=ln->node.observer_id;
    before_flush_boundary=boundary_calls;
    begin(ln); call(ln->obj_id,"data");
    obs_test_lease_check(OBS_DAEMON_BOUNDARY_PENDING,before_flush_ap,false,false);
    assert(!completed(ln,&cap) && epoch(ln) && obs_daemon_scope_mapped());
    ln->req.complete_cb=pending_flush;
    puts("LOSS_READY");
    uloop_run_timeout(5000);
    assert(transport_loss_seen && pending_flush_seen && !completed(ln,&cap));
    /* The broker is gone. Local objects are still allocated in the fixture,
     * do not attempt a new RPC for teardown; normal process exit follows. */
    puts("PASS actual broker EOF revokes completed evidence/session before delegating existing loss callback");
}
static void scope_boundary_fixture(const char *mode)
{
    usteer_local_nodes_init(ubus_ctx);
    struct usteer_local_node *ln=avl_find_element(&local_nodes,obj.name,ln,node.avl);
    assert(ln && obs_daemon_scope_mapped());
    uloop_timeout_cancel(&ln->update);
    uint64_t old_gap=obs_daemon_gap_token(), old_config=usteer_policy_config_generation;
    if(!strcmp(mode,"scope-event-boundary")) {
        struct obs_runtime_state prior,after;
        uint64_t old_revision=obs_daemon_revision();
        assert(obs_daemon_owner_state(71,&prior) && observer_discovery.valid);
        obs_test_lease_seed();
        /* Inject malformed DATA at the real object-add callback on a
         * private broker session; no new AP or legacy membership change.
         * This was an observed discovery loss without a revision fence. */
        usteer_event_handler(ubus_ctx,NULL,"ubus.object.add",NULL);
        assert(!observer_discovery.valid && observer_discovery.bad &&
            observer_mapping.blocked && !obs_daemon_scope_mapped());
        assert(obs_daemon_gap_token()==old_gap && obs_daemon_revision()==old_revision &&
            usteer_policy_config_generation==old_config);
        assert(obs_daemon_owner_state(71,&after) && after.serial==prior.serial+1 &&
            after.phase==OBS_RUNTIME_WAIT_AUTHORITY);
        obs_test_lease_check(OBS_DAEMON_BOUNDARY_REVOKE,0,false,true);
        puts("PASS malformed object-add callback revokes discovery and runtime owner without legacy revision change");
        usteer_free_node(ubus_ctx,ln);
        return;
    }
    if(!strcmp(mode,"scope-startup-context")) {
        assert(!ln->node.freq);
        struct obs_startup_scope provisional={0};
        struct obs_startup_view view={
            .session=obs_daemon_session(),.config=old_config,.gap=old_gap,
            .revision=obs_daemon_revision(),.count=1,
            .members={{.ap=ln->node.observer_id,.context=ln->node.telemetry_context,
                .peer=ln->obj_id,.frequency=ln->node.freq,.enabled=!ln->node.disabled,
                .subscribed=ln->observer_subscribed}}};
        uint64_t old_revision=view.revision;
        struct obs_discovery original=observer_discovery;
        assert(obs_startup_begin(&provisional,&observer_mapping,&observer_discovery,
            &view,&observer_requests,&observer_completed,observer_now()));
        assert(obs_startup_check(&provisional,&observer_discovery,&view,
            &observer_requests,&observer_completed,observer_now())==OBS_STARTUP_WAIT_CONTEXT);
        begin(ln);
        call(ln->obj_id,"data");
        uint64_t data_gap=obs_daemon_gap_token(),data_revision=obs_daemon_revision();
        /* The existing request was issued before context learning. The
         * DATA path invalidates the context and rejects the old binding.
         * Never collapse these separate observed losses into one benign
         * startup transition to make the candidate appear ready. */
        assert(data_gap>old_gap && data_gap-old_gap>1);
        view.gap=data_gap; view.revision=data_revision;
        view.members[0].context=ln->node.telemetry_context;
        view.members[0].frequency=ln->node.freq;
        assert(!obs_startup_transition(&provisional,OBS_STARTUP_CONTEXT,ln->node.observer_id,
            &observer_discovery,&view,&observer_requests,&observer_completed,observer_now()));
        assert(provisional.blocked);
        call(ln->obj_id,"finish_ok");
        uint64_t terminal_gap=obs_daemon_gap_token(),terminal_revision=obs_daemon_revision();
        assert(terminal_gap>data_gap);
        fprintf(stderr,"startup context trace: DATA gap_delta=%llu revision_delta=%llu; STATUS gap_delta=%llu revision_delta=%llu\n",
            (unsigned long long)(data_gap-old_gap),(unsigned long long)(data_revision-old_revision),
            (unsigned long long)(terminal_gap-data_gap),(unsigned long long)(terminal_revision-data_revision));
        assert(ln->node.freq==2462 && ln->node.n_assoc==1);
        assert(!epoch(ln));
        struct obs_completed_ap cap;
        assert(!completed(ln,&cap));
        puts("PASS actual first get_clients frequency learning invalidates initial mapping and refuses unsettled capture");
        puts("PASS actual startup multi-boundary DATA and terminal loss cannot be coalesced into provisional context transition");
        /* A later actual collection may settle the known context, but
         * cannot revive discovery mapping or the blocked provisional owner. */
        begin(ln); call(ln->obj_id,"data"); call(ln->obj_id,"finish_ok");
        assert(epoch(ln) && completed(ln,&cap) && cap.count==1);
        view.gap=obs_daemon_gap_token(); view.revision=obs_daemon_revision();
        assert(obs_startup_check(&provisional,&observer_discovery,&view,
            &observer_requests,&observer_completed,observer_now())==OBS_STARTUP_BLOCKED);
        assert(!obs_startup_begin(&provisional,&observer_mapping,&observer_discovery,
            &view,&observer_requests,&observer_completed,observer_now()));
        assert(!memcmp(&original,&observer_discovery,sizeof(original)));
        struct obs_runtime_state owner_state;
        assert(obs_daemon_owner_state(71,&owner_state) &&
            owner_state.phase==OBS_RUNTIME_WAIT_AUTHORITY);
        puts("PASS actual post-startup settled capture cannot revive blocked provisional owner or grant authority");
    } else {
        assert(!strcmp(mode,"scope-config-boundary"));
        /* A real accepted no-op config in this isolated fixture; no UCI. */
        assert(!usteer_config_apply(NULL,false,true));
        assert(obs_daemon_scope_mapped() && usteer_policy_config_generation==old_config);
        assert(!usteer_config_apply(NULL,false,false));
        assert(usteer_policy_config_generation==old_config+1);
        puts("PASS actual accepted config revokes scope while validate-only leaves mapping intact");
    }
    assert(observer_mapping.blocked && !observer_mapping.bound && !obs_daemon_scope_mapped());
    observer_scope_bind();
    assert(observer_mapping.blocked && !observer_mapping.bound);
    assert(observer_discovery.valid); /* original historical discovery not rewritten */
    usteer_free_node(ubus_ctx,ln);
}
static void scope_disable_node(struct usteer_node *node)
{
    if(!strcmp(usteer_node_name(node),extra.name))
        strcpy(node->ssid,"synthetic-not-allowed");
}
static void scope_negative(const char *mode)
{
    struct usteer_node_handler hook={.init_node=scope_disable_node};
    struct blob_buf filter={0};
    if(!strcmp(mode,"scope-disabled")) {
        assert(!blob_buf_init(&filter,0));
        void *arr=blobmsg_open_array(&filter,"ssid_list");
        assert(!blobmsg_add_string(&filter,NULL,"synthetic-allowed"));
        blobmsg_close_array(&filter,arr);
        config_set_ssid_list(blob_data(filter.head));
        list_add(&hook.list,&node_handlers);
    }
    usteer_local_nodes_init(ubus_ctx);
    assert(!obs_daemon_scope_mapped() && observer_mapping.blocked);
    unsigned int n=0, disabled=0;
    while(!avl_is_empty(&local_nodes)) {
        struct usteer_local_node *ln=avl_first_element(&local_nodes,ln,node.avl);
        if(ln->node.disabled) {++disabled; assert(!ln->observer_subscribed);}
        usteer_free_node(ubus_ctx,ln); ++n;
    }
    if(!strcmp(mode,"scope-disabled")) {
        assert(n==2 && disabled==1);
        list_del(&hook.list);
        config_set_ssid_list(NULL);
        blob_buf_free(&filter);
        puts("PASS actual disabled AP retained in discovered membership but cannot map expected enabled scope");
    } else {
        assert(n==2 && !disabled);
        puts("PASS actual missing or unexpected expected-set member refuses mapping without truncating legacy APs");
    }
}
int main(int argc, char **argv)
{
    assert(argc == 3);
    setvbuf(stdout, NULL, _IONBF, 0);
    usteer_init_defaults();
    config.local_mode = true;
    config.syslog = false;
    uloop_init();
    ubus_ctx = ubus_connect(argv[2]);
    assert(ubus_ctx);
    ubus_add_uloop(ubus_ctx);
    if (!strcmp(argv[1], "server") || !strcmp(argv[1], "topology-server")) {
        assert(!ubus_add_object(ubus_ctx, &obj));
        if (!strcmp(argv[1], "topology-server"))
            assert(!ubus_add_object(ubus_ctx, &extra));
        puts("READY");
        uloop_run();
        return 0;
    }
    if(!strcmp(argv[1],"topology-client") || !strcmp(argv[1],"scope-disabled"))
        assert(obs_daemon_scope_configure("hostapd.synthetic-async,hostapd.synthetic-topology-extra"));
    if(!strcmp(argv[1],"transport-client") || !strcmp(argv[1],"scope-startup-context") ||
        !strcmp(argv[1],"scope-config-boundary") || !strcmp(argv[1],"scope-event-boundary"))
        assert(obs_daemon_scope_configure("hostapd.synthetic-async"));
    if(!strcmp(argv[1],"scope-extra"))
        assert(obs_daemon_scope_configure("hostapd.synthetic-async"));
    if(!strcmp(argv[1],"scope-missing"))
        assert(obs_daemon_scope_configure("hostapd.synthetic-async,hostapd.synthetic-missing"));
    assert(obs_daemon_start(71));
    struct obs_runtime_state runtime;
    assert(obs_daemon_owner_state(71,&runtime) && runtime.phase==OBS_RUNTIME_WAIT_AUTHORITY && runtime.serial==1);
    obs_daemon_coverage_set(true);
    if (!strcmp(argv[1],"scope-startup-context") || !strcmp(argv[1],"scope-config-boundary") ||
        !strcmp(argv[1],"scope-event-boundary")) {
        scope_boundary_fixture(argv[1]);
        goto cleanup;
    }
    if (!strncmp(argv[1],"scope-",6)) {
        scope_negative(argv[1]);
        goto cleanup;
    }
    if (!strcmp(argv[1], "transport-client")) {
        transport_fixture();
        goto cleanup;
    }
    if (!strcmp(argv[1],"fault-client") || !strcmp(argv[1],"stop-client")) {
        terminal_boundary_fixture(!strcmp(argv[1],"fault-client"));
        goto cleanup;
    }
    if (!strcmp(argv[1], "boundary-client")) {
        boundary_fixture();
        goto cleanup;
    }
    if (!strcmp(argv[1], "report-client")) {
        report_fixture();
        goto cleanup;
    }
    if (!strcmp(argv[1], "overlap-client")) {
        overlap_fixture();
        goto cleanup;
    }
    if (!strcmp(argv[1], "capture-client")) {
        capture_both();
        goto cleanup;
    }
    if (!strcmp(argv[1], "topology-client") || !strcmp(argv[1], "empty-client")) {
        topology_fixture(!strcmp(argv[1], "empty-client"), argv[2]);
        goto cleanup;
    }
    uint32_t id;
    assert(!ubus_lookup_id(ubus_ctx, obj.name, &id));
    usteer_local_nodes_init(ubus_ctx); /* actual existing lookup + subscription */
    struct usteer_local_node *ln = avl_find_element(&local_nodes, obj.name, ln, node.avl);
    assert(ln && ln->obj_id == id);
    struct obs_discovery captured;
    uint64_t read_at = observer_now();
    fprintf(stderr, "discovery state active=%d valid=%d bad=%d blocked=%d count=%u session=%d token=%d config_match=%d time_ok=%d\n",
        observer_discovery.active, observer_discovery.valid, observer_discovery.bad,
        observer_discovery.blocked, observer_discovery.count, observer_discovery.session == 71,
        observer_discovery.serial != 0, observer_discovery.config == usteer_policy_config_generation,
        read_at >= observer_discovery.completed_ms && read_at >= observer_discovery.captured_ms &&
        read_at - observer_discovery.captured_ms < OBS_DISCOVERY_TTL_MS);
    assert(obs_discovery_read(&observer_discovery,71,usteer_policy_config_generation,read_at,&captured));
    assert(captured.count == 1 && captured.members[0].peer == id &&
        captured.members[0].ap == ln->node.observer_id && captured.serial);
    assert(!obs_discovery_read(&observer_discovery,71,usteer_policy_config_generation,
        captured.captured_ms+OBS_DISCOVERY_TTL_MS,&captured));
    puts("PASS actual private broker discovery terminal and exact membership; no expiry renewal");
    uloop_timeout_cancel(&ln->update);
    ln->node.freq = 2462;
    usteer_telemetry_context_changed(&ln->node);
    begin(ln);
    call(id, "data");
    assert(ln->node.n_assoc == 1 && entry(ln)->connected == STA_CONNECTED);
    assert(epoch(ln) == 0); /* DATA is not terminal success. */
    struct obs_completed_ap cap;
    assert(!completed(ln,&cap));
    call(id, "finish_error");
    assert(epoch(ln) == 0 && ln->node.n_assoc == 1);
    assert(!completed(ln,&cap));
    begin(ln);
    call(id, "data");
    assert(epoch(ln) == 0);
    assert(!completed(ln,&cap));
    uint64_t receipt=0;
    for (unsigned int i=0;i<OBS_LIFE_AP_MAX;++i)
        if (observer_requests.slots[i].binding.ap==ln->node.observer_id)
            receipt=observer_requests.slots[i].captured_ms;
    assert(receipt);
    call(id, "finish_ok");
    assert(epoch(ln) != 0);
    assert(completed(ln,&cap) && cap.count==1 && cap.capture_id &&
        cap.captured_ms==receipt && cap.rows[0].epoch==epoch(ln) &&
        cap.rows[0].entry==entry(ln)->observer_id);
    uint64_t first_capture=cap.capture_id;
    assert(!obs_completed_read(&observer_completed,observer_capture_fence(ln),
        receipt+OBS_REQ_TTL_MS,&cap));
    puts("PASS real DATA remains staged until terminal success; error refuses epoch");
    uint64_t first_epoch = epoch(ln);
    begin(ln);
    assert(!completed(ln,&cap));
    call(id, "data");
    call(id, "finish_ok");
    assert(epoch(ln) == first_epoch); /* unchanged observation, no epoch churn */
    assert(completed(ln,&cap) && cap.capture_id>first_capture && cap.rows[0].epoch==first_epoch);
    puts("PASS actual completed AP token minted only at terminal, original receipt and pending/expiry fences");
    /* Old epoch remains nonzero while new DATA is staged, so connected
     * marker alone must not authorize a new collection. */
    const uint8_t test_bssid[6]={2,0,0,0,1,1};
    memcpy(ln->node.bssid,test_bssid,6);
    struct sta_info *si=entry(ln);
    struct obs_uplink_capture up;
    struct obs_downlink_capture down;
    struct usteer_report_metadata lm={.present=1u<<REPORT_DIALOG_TOKEN};
    lm.value[REPORT_DIALOG_TOKEN]=1;
    usteer_update_time(); usteer_sta_info_update(si,-65,true);
    assert(obs_daemon_uplink_read(si,observer_now(),&up));
    struct usteer_measurement_report *mr=usteer_telemetry_add(si->sta,&ln->node,&ln->node,
        MEAS_SOURCE_LINK,99,40,current_time,&lm);
    assert(mr && obs_daemon_downlink_read(mr,MEAS_SOURCE_LINK,observer_now(),&down));
    uint64_t up_id=up.capture_id, down_id=down.capture_id;
    begin(ln); call(id,"data");
    assert(epoch(ln)==first_epoch && si->connected==STA_CONNECTED);
    assert(!obs_daemon_uplink_read(si,observer_now(),&up) &&
        !obs_daemon_downlink_read(mr,MEAS_SOURCE_LINK,observer_now(),&down));
    usteer_update_time(); usteer_sta_info_update(si,-66,true);
    lm.value[REPORT_DIALOG_TOKEN]++;
    assert(usteer_telemetry_add(si->sta,&ln->node,&ln->node,MEAS_SOURCE_LINK,98,40,current_time,&lm)==mr);
    assert(!obs_daemon_uplink_read(si,observer_now(),&up) &&
        !obs_daemon_downlink_read(mr,MEAS_SOURCE_LINK,observer_now(),&down));
    call(id,"finish_ok");
    assert(epoch(ln)==first_epoch && !obs_daemon_uplink_read(si,observer_now(),&up) &&
        !obs_daemon_downlink_read(mr,MEAS_SOURCE_LINK,observer_now(),&down));
    usteer_update_time(); usteer_sta_info_update(si,-67,true);
    lm.value[REPORT_DIALOG_TOKEN]++;
    assert(usteer_telemetry_add(si->sta,&ln->node,&ln->node,MEAS_SOURCE_LINK,97,40,current_time,&lm)==mr);
    assert(obs_daemon_uplink_read(si,observer_now(),&up) && up.capture_id>up_id &&
        obs_daemon_downlink_read(mr,MEAS_SOURCE_LINK,observer_now(),&down) && down.capture_id>down_id);
    puts("PASS actual staged DATA with old epoch refuses new uplink/downlink bindings until terminal; no retrofit");
    begin(ln);
    call(id, "finish_ok");
    assert(!epoch(ln) && ln->node.n_assoc == 1);
    begin(ln);
    call(id, "data");
    call(id, "data");
    call(id, "finish_ok");
    assert(!epoch(ln) && ln->node.n_assoc == 1);
    begin(ln);
    call(id, "bad_data");
    call(id, "finish_ok");
    assert(!epoch(ln) && ln->node.n_assoc == 1);
    assert(!completed(ln,&cap));
    puts("PASS real missing, duplicate, malformed DATA fail closed; repeat preserves epoch");
    begin(ln);
    call(id, "data");
    usteer_local_node_state_reset(ln);
    call(id, "data"); /* late DATA after real abort */
    call(id, "finish_ok");
    assert(!epoch(ln) && ln->node.n_assoc == 1);
    assert(!obs_req_cancel(&observer_requests, ln->node.observer_id));
    begin(ln);
    call(id, "data");
    call(id, "finish_ok");
    assert(epoch(ln) > first_epoch);
    puts("PASS real abort discards stage and late DATA/STATUS; fresh retry succeeds");
    begin(ln);
    call(id, "data");
    usteer_telemetry_context_changed(&ln->node);
    call(id, "finish_ok");
    assert(!epoch(ln));
    begin(ln);
    call(id, "data");
    ++usteer_policy_config_generation; /* synthetic accepted-generation boundary */
    call(id, "finish_ok");
    assert(!epoch(ln));
    begin(ln);
    call(id, "data");
    /* An intervening actual disconnect advances the ledger revision. */
    call(id, "finish_ok");
    assert(epoch(ln));
    begin(ln);
    call(id, "data");
    usteer_sta_disconnected(entry(ln));
    call(id, "finish_ok");
    assert(!epoch(ln));
    puts("PASS real context and disconnect, synthetic config-generation change fence terminal commit");
    begin(ln);
    call(id, "empty_data");
    call(id, "finish_ok");
    assert(!epoch(ln) && !ln->node.n_assoc);
    assert(completed(ln,&cap) && !cap.count && cap.capture_id>first_capture);
    begin(ln);
    call(id, "data");
    call(id, "finish_ok");
    assert(epoch(ln) > first_epoch);
    puts("PASS real valid empty census and next confirmed association");
    begin(ln);
    call(id, "data");
    usteer_free_node(ubus_ctx, ln);
    assert(!observer_discovery.valid && observer_discovery.bad);
    for (unsigned int i=0;i<OBS_LIFE_AP_MAX;++i)
        assert(!observer_completed.slots[i].valid);
    call(id, "data");
    call(id, "finish_ok");
    assert(avl_is_empty(&stations) && avl_is_empty(&local_nodes));
    for (unsigned int i = 0; i < OBS_LIFE_AP_MAX; ++i)
        assert(!observer_requests.slots[i].ticket);
    puts("PASS actual AP teardown aborts pending stage and ignores late wire response");
cleanup:
    obs_daemon_coverage_set(false);
    obs_daemon_stop();
    ubus_free(ubus_ctx);
    ubus_ctx = NULL;
    blob_buf_free(&b);
    uloop_done();
    return 0;
}
