/* SPDX-License-Identifier: GPL-2.0-only */
/* Two synthetic APs with explicitly released DATA/STATUS; private ubus only. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <libubus.h>
#include <libubox/blobmsg_json.h>
struct peer {
    struct ubus_object obj;
    struct ubus_request_data pending;
    bool held, released;
    const char *label,*mac,*nr;
    unsigned freq, channel, op_class;
};
static struct peer peers[2];
/* Only the churn supervisor enables periodic synthetic census replies.
 * Epoch changes are input stimuli, not an Observer authority or RF token. */
static unsigned churn_epoch;
static void churn_census(struct ubus_context *ctx,struct peer *p,
                         struct ubus_request_data *req)
{
    struct blob_buf b={};
    unsigned phase=churn_epoch%6, side=p==&peers[1];
    unsigned count=(phase==2 || phase==4)?0:phase==3?16:1;
    assert(!blob_buf_init(&b,0));
    blobmsg_add_u32(&b,"freq",p->freq);
    void *clients=blobmsg_open_table(&b,"clients");
    for(unsigned i=0;i<count;++i) {
        char mac[18];
        unsigned id=phase==3?16+16*side+i:1+(phase==1?1-side:side);
        assert(snprintf(mac,sizeof(mac),"02:00:00:00:00:%02x",id)==17);
        void *row=blobmsg_open_table(&b,mac);
        blobmsg_add_u8(&b,"assoc",1);
        void *rrm=blobmsg_open_array(&b,"rrm");
        blobmsg_add_u32(&b,"",1);blobmsg_close_array(&b,rrm);
        blobmsg_close_table(&b,row);
    }
    blobmsg_close_table(&b,clients);
    assert(!ubus_send_reply(ctx,req,b.head));
    blob_buf_free(&b);
    printf("CHURN %u %s %u\n",churn_epoch,p->label,count);fflush(stdout);
}
/* Requests sent from the same broker connection before the token-9
 * synchronous RPC reply. Pinned libubus queues inbound INVOKEs while
 * stack_depth > 0 and drains them FIFO before returning to timers.
 * Never wait for the daemon inside this AP RPC. */
static uint32_t daemon_id;
static bool burst_armed;
static struct ubus_notify_request burst_queries[5];
static struct ubus_request burst_configs[2];
static bool burst_seen[5],config_seen[2];
static void burst_status(struct ubus_notify_request *req,int idx,int ret)
{
    unsigned n=req-burst_queries;
    assert(n<ARRAY_SIZE(burst_queries) && idx>0 && !burst_seen[n]);
    assert(ret==(n==2?0:1));
    burst_seen[n]=true;
    printf("BTM STATUS query%u %d\n",n,ret);fflush(stdout);
}
static void burst_config_status(struct ubus_request *req,int ret)
{
    unsigned n=req-burst_configs;
    assert(n<ARRAY_SIZE(burst_configs) && !config_seen[n] && ret==0);
    config_seen[n]=true;
    printf("BTM STATUS config%u %d\n",n,ret);fflush(stdout);
}
static void burst_query(struct ubus_context *ctx,struct peer *p,unsigned n,unsigned token)
{
    struct blob_buf b={};
    assert(!blob_buf_init(&b,0));
    blobmsg_add_string(&b,"address",p->mac);
    blobmsg_add_u8(&b,"dialog-token",token);
    assert(!ubus_notify_async(ctx,&p->obj,"bss-transition-query",b.head,&burst_queries[n]));
    burst_queries[n].status_cb=burst_status;
    ubus_complete_request_async(ctx,&burst_queries[n].req);
    blob_buf_free(&b);
}
static void burst_config(struct ubus_context *ctx,unsigned n,bool suppress)
{
    struct blob_buf b={};
    assert(!blob_buf_init(&b,0));
    blobmsg_add_u8(&b,"suppress_btm_query_replies",suppress);
    assert(!ubus_invoke_async(ctx,daemon_id,"update_config",b.head,&burst_configs[n]));
    burst_configs[n].complete_cb=burst_config_status;
    ubus_complete_request_async(ctx,&burst_configs[n]);
    blob_buf_free(&b);
}
static void btm_burst(struct ubus_context *ctx,struct peer *p)
{
    assert(burst_armed && daemon_id && p==&peers[0]);
    burst_armed=false;
    burst_query(ctx,p,0,10); /* old generation */
    burst_query(ctx,p,1,10); /* duplicate old */
    burst_config(ctx,0,true);
    burst_query(ctx,p,2,11); /* suppressed */
    burst_config(ctx,1,false);
    burst_query(ctx,p,3,12); /* new generation */
    burst_query(ctx,p,4,12); /* duplicate new */
    puts("BTM BURST sent before token9 reply");fflush(stdout);
    /* No synchronous call or event-loop dispatch in this function. */
}
static void record_call(struct peer *p,const char *method,struct blob_attr *msg)
{
    char *json=msg?blobmsg_format_json(msg,true):NULL;
    printf("CALL %s %s %s\n",p->label,method,json?json:"{}");
    free(json);
    printf("BLOB %s %s ",p->label,method);
    if(msg) {
        const unsigned char *bytes=blob_data(msg);
        for(unsigned i=0;i<blob_len(msg);i++) printf("%02x",bytes[i]);
    }
    puts("");fflush(stdout);
}
/* Explicit server-side barrier: B's deferred census response is sent
 * from A's legacy BTM handler, before its own reply. */
static bool reentry_armed;
static void reentry_release(struct ubus_context *ctx)
{
    struct peer *p=&peers[1];
    const char *mode=getenv("OBSERVER_DAEMON_REENTRY");
    assert(reentry_armed && mode && p->held && !p->released);
    bool ok=!strcmp(mode,"ok");
    assert(ok || !strcmp(mode,"error"));
    reentry_armed=false;
    struct blob_buf reply={};
    if(ok) {
        assert(!blob_buf_init(&reply,0));
        blobmsg_add_u32(&reply,"freq",p->freq);
        void *clients=blobmsg_open_table(&reply,"clients");
        void *row=blobmsg_open_table(&reply,p->mac);
        blobmsg_add_u8(&reply,"assoc",1);
        void *rrm=blobmsg_open_array(&reply,"rrm");
        blobmsg_add_u32(&reply,"",1);
        blobmsg_close_array(&reply,rrm);
        blobmsg_close_table(&reply,row);
        blobmsg_close_table(&reply,clients);
        assert(!ubus_send_reply(ctx,&p->pending,reply.head));
        blob_buf_free(&reply);
    }
    ubus_complete_deferred_request(ctx,&p->pending,ok?0:UBUS_STATUS_UNKNOWN_ERROR);
    p->held=false;p->released=true;
    printf("REENTRY RELEASE B %s before BTM reply\n",mode);fflush(stdout);
}
static int ap_call(struct ubus_context *ctx,struct ubus_object *obj,
    struct ubus_request_data *req,const char *method,struct blob_attr *msg)
{
    struct peer *p=container_of(obj,struct peer,obj);
    struct blob_buf b={};
    record_call(p,method,msg);
    if(!strcmp(method,"get_clients")) {
        if(getenv("OBSERVER_CHURN_FIXTURE")) { churn_census(ctx,p,req);return 0; }
        assert(!p->held && !p->released);
        ubus_defer_request(ctx,req,&p->pending); p->held=true;
        printf("HELD %s\n",p->label);fflush(stdout);
        return 0;
    }
    assert(!blob_buf_init(&b,0));
    if(!strcmp(method,"get_status")) {
        blobmsg_add_string(&b,"ssid","synthetic");
        blobmsg_add_u32(&b,"freq",p->freq);
        blobmsg_add_u32(&b,"channel",p->channel);
        blobmsg_add_u32(&b,"op_class",p->op_class);
        blobmsg_add_u32(&b,"beacon_interval",100);
    } else if(!strcmp(method,"rrm_nr_get_own")) {
        void *a=blobmsg_open_array(&b,"value");
        blobmsg_add_string(&b,"",p->nr);
        blobmsg_add_string(&b,"","synthetic");
        blobmsg_add_string(&b,"",p==&peers[0]?"02000000010100000000510b00":"02000000010200000000732400");
        blobmsg_close_array(&b,a);
    }
    if(!strcmp(method,"bss_transition_request") && reentry_armed) {
        assert(p==&peers[0]);
        reentry_release(ctx);
    }
    if(!strcmp(method,"bss_transition_request") && burst_armed)
        btm_burst(ctx,p);
    assert(!ubus_send_reply(ctx,req,b.head));
    blob_buf_free(&b);
    return 0;
}
static const struct ubus_method ap_methods[]={
    UBUS_METHOD_NOARG("notify_response",ap_call),
    UBUS_METHOD_NOARG("bss_mgmt_enable",ap_call),
    UBUS_METHOD_NOARG("get_clients",ap_call),
    UBUS_METHOD_NOARG("get_status",ap_call),
    UBUS_METHOD_NOARG("rrm_nr_set",ap_call),
    UBUS_METHOD_NOARG("rrm_nr_get_own",ap_call),
    UBUS_METHOD_NOARG("link_measurement_req",ap_call),
    UBUS_METHOD_NOARG("rrm_beacon_req",ap_call),
    UBUS_METHOD_NOARG("bss_transition_request",ap_call),
    UBUS_METHOD_NOARG("del_client",ap_call),
};
static struct ubus_object_type ap_type=UBUS_OBJECT_TYPE("trace.ap",ap_methods);
/* Per-subscriber status is the legacy decision, not the aggregate notify
 * result (the broker reports aggregate success even on a subscriber deny). */
static unsigned notify_count;
static int notify_status;
static void capture_notify_status(struct ubus_notify_request *req,int idx,int ret)
{
    (void)req;
    assert(idx>0);
    notify_count++;
    notify_status=ret;
}
static void policy_notify(struct ubus_context *ctx,struct peer *p,
    struct blob_buf *b,const char *method)
{
    struct ubus_notify_request request;
    const bool denied=!strcmp(method,"deny_probe");
    const bool auth=!strcmp(method,"accept_auth");
    const char *event=auth?"auth":"probe";
    blobmsg_add_string(b,"address","02:00:00:00:00:03");
    blobmsg_add_u32(b,"freq",p->freq);
    blobmsg_add_u32(b,"signal",(uint32_t)((denied || auth)?-90:-55));
    notify_count=0;notify_status=-1;
    assert(!ubus_notify_async(ctx,&p->obj,event,b->head,&request));
    request.status_cb=capture_notify_status;
    assert(!ubus_complete_request(ctx,&request.req,500));
    assert(notify_count==1 && notify_status==(denied?17:0));
    printf("NOTIFY_STATUS %s %d\n",method,notify_status);fflush(stdout);
}
static int control_call(struct ubus_context *ctx,struct ubus_object *obj,
    struct ubus_request_data *req,const char *method,struct blob_attr *msg)
{
    struct blob_buf b={};
    printf("MARK %s\n",method);fflush(stdout);
    assert(!blob_buf_init(&b,0));
    if(!strcmp(method,"churn_next")) {
        const char *churn_mode=getenv("OBSERVER_CHURN_FIXTURE");
        assert(churn_mode && churn_epoch<(!strcmp(churn_mode,"soak")?300u:30u));
        ++churn_epoch;
    } else if(!strcmp(method,"release_a") || !strcmp(method,"release_b")) {
        struct peer *p=&peers[!strcmp(method,"release_b")];
        assert(p->held && !p->released);
        blobmsg_add_u32(&b,"freq",p->freq);
        void *clients=blobmsg_open_table(&b,"clients");
        void *row=blobmsg_open_table(&b,p->mac);
        blobmsg_add_u8(&b,"assoc",1);
        void *rrm=blobmsg_open_array(&b,"rrm");
        blobmsg_add_u32(&b,"",getenv("OBSERVER_BEACON_FIXTURE") && p==&peers[0]?33:1);blobmsg_close_array(&b,rrm);
        blobmsg_close_table(&b,row);blobmsg_close_table(&b,clients);
        assert(!ubus_send_reply(ctx,&p->pending,b.head));
        ubus_complete_deferred_request(ctx,&p->pending,0);
        p->held=false;p->released=true;
    } else if(!strcmp(method,"query_reentry") || !strcmp(method,"query_reentry_fresh")) {
        assert(getenv("OBSERVER_DAEMON_REENTRY") && peers[0].released);
        bool first=!strcmp(method,"query_reentry");
        assert(!reentry_armed);
        if(first) {
            assert(peers[1].held && !peers[1].released);
            reentry_armed=true;
        } else assert(peers[1].released && !peers[1].held);
        blobmsg_add_string(&b,"address",peers[0].mac);
        blobmsg_add_u8(&b,"dialog-token",first?9:10);
        assert(!ubus_notify(ctx,&peers[0].obj,"bss-transition-query",b.head,-1));
    } else if(!strcmp(method,"deny_probe") || !strcmp(method,"accept_auth") ||
              !strcmp(method,"accept_probe")) {
        assert(peers[0].released && peers[1].released);
        policy_notify(ctx,&peers[0],&b,method);
    } else if(!strcmp(method,"resource_probe")) {
        struct ubus_notify_request request;
        struct peer *p=&peers[0];
        assert(getenv("OBSERVER_RESOURCE_FIXTURE") && p->released);
        blobmsg_add_string(&b,"address",p->mac);
        blobmsg_add_u32(&b,"freq",p->freq);
        blobmsg_add_u32(&b,"signal",(uint32_t)-62);
        notify_count=0;notify_status=-1;
        assert(!ubus_notify_async(ctx,&p->obj,"probe",b.head,&request));
        request.status_cb=capture_notify_status;
        assert(!ubus_complete_request(ctx,&request.req,500));
        assert(notify_count==1 && notify_status==0);
    } else if(!strcmp(method,"remote_probe_active") || !strcmp(method,"remote_probe_local") ||
              !strcmp(method,"remote_probe_recovered")) {
        struct ubus_notify_request request;
        struct peer *p=&peers[0];
        assert(p->released);
        const char *mac=!strcmp(method,"remote_probe_active")?"02:00:00:00:00:04":
            !strcmp(method,"remote_probe_local")?"02:00:00:00:00:05":"02:00:00:00:00:06";
        blobmsg_add_string(&b,"address",mac);
        blobmsg_add_u32(&b,"freq",p->freq);
        blobmsg_add_u32(&b,"signal",(uint32_t)-65);
        notify_count=0;notify_status=-1;
        assert(!ubus_notify_async(ctx,&p->obj,"probe",b.head,&request));
        request.status_cb=capture_notify_status;
        assert(!ubus_complete_request(ctx,&request.req,500));
        assert(notify_count==1 && notify_status==0);
        printf("REMOTE PROBE %s 0\n",method);fflush(stdout);
    } else {
        struct peer *p=&peers[0];
        const char *event;
        assert(p->released);
        blobmsg_add_string(&b,"address",p->mac);
        if(!strcmp(method,"probe_one") || !strcmp(method,"probe_two")) {
            event="probe";
            blobmsg_add_u32(&b,"freq",p->freq);
            blobmsg_add_u32(&b,"signal",(uint32_t)(!strcmp(method,"probe_one")?-62:-63));
        } else if(!strcmp(method,"beacon_good") || !strcmp(method,"beacon_repeat") ||
                  !strcmp(method,"beacon_missing") || !strcmp(method,"beacon_mismatch")) {
            assert(getenv("OBSERVER_BEACON_FIXTURE") && peers[1].released);
            event="beacon-report";
            blobmsg_add_string(&b,"bssid",peers[1].nr);
            blobmsg_add_u16(&b,"rcpi",100);
            blobmsg_add_u16(&b,"rsni",40);
            if(strcmp(method,"beacon_missing"))
                blobmsg_add_u16(&b,"op-class",115);
            blobmsg_add_u16(&b,"channel",!strcmp(method,"beacon_mismatch")?40:36);
            blobmsg_add_u64(&b,"start-time",!strcmp(method,"beacon_missing")?200:
                            !strcmp(method,"beacon_mismatch")?300:100);
            blobmsg_add_u16(&b,"duration",30);
        } else if(!strcmp(method,"link_report")) {
            event="link-measurement-report";
            blobmsg_add_u16(&b,"rcpi",100);
            blobmsg_add_u16(&b,"rsni",40);
            blobmsg_add_u16(&b,"dialog-token",1);
        } else {
            assert(!strcmp(method,"query_suppressed") || !strcmp(method,"query_allowed") ||
                   !strcmp(method,"query_fresh"));
            event="bss-transition-query";
            if(!strcmp(method,"query_allowed")) {
                assert(!daemon_id && !ubus_lookup_id(ctx,"usteer",&daemon_id));
                burst_armed=true;
            }
            if(!strcmp(method,"query_fresh")) {
                assert(!burst_armed);
                for(unsigned i=0;i<ARRAY_SIZE(burst_seen);i++) assert(burst_seen[i]);
                for(unsigned i=0;i<ARRAY_SIZE(config_seen);i++) assert(config_seen[i]);
            }
            blobmsg_add_u8(&b,"dialog-token",!strcmp(method,"query_suppressed")?7:
                          !strcmp(method,"query_allowed")?9:10);
        }
        assert(!ubus_notify(ctx,&p->obj,event,b.head,-1));
    }
    blob_buf_free(&b);
    return 0;
}
static const struct ubus_method ctrl_methods[]={
    UBUS_METHOD_NOARG("churn_next",control_call),
    UBUS_METHOD_NOARG("release_a",control_call),
    UBUS_METHOD_NOARG("release_b",control_call),
    UBUS_METHOD_NOARG("probe_one",control_call),
    UBUS_METHOD_NOARG("resource_probe",control_call),
    UBUS_METHOD_NOARG("probe_two",control_call),
    UBUS_METHOD_NOARG("link_report",control_call),
    UBUS_METHOD_NOARG("beacon_good",control_call),
    UBUS_METHOD_NOARG("beacon_repeat",control_call),
    UBUS_METHOD_NOARG("beacon_missing",control_call),
    UBUS_METHOD_NOARG("beacon_mismatch",control_call),
    UBUS_METHOD_NOARG("query_suppressed",control_call),
    UBUS_METHOD_NOARG("query_allowed",control_call),
    UBUS_METHOD_NOARG("query_fresh",control_call),
    UBUS_METHOD_NOARG("query_reentry",control_call),
    UBUS_METHOD_NOARG("query_reentry_fresh",control_call),
    UBUS_METHOD_NOARG("deny_probe",control_call),
    UBUS_METHOD_NOARG("accept_auth",control_call),
    UBUS_METHOD_NOARG("accept_probe",control_call),
    UBUS_METHOD_NOARG("remote_probe_active",control_call),
    UBUS_METHOD_NOARG("remote_probe_local",control_call),
    UBUS_METHOD_NOARG("remote_probe_recovered",control_call),
};
static struct ubus_object_type ctrl_type=UBUS_OBJECT_TYPE("trace.control",ctrl_methods);
static struct ubus_object ctrl={.name="trace.control",.type=&ctrl_type,.methods=ctrl_methods,.n_methods=ARRAY_SIZE(ctrl_methods)};
int main(int argc,char **argv)
{
    assert(argc==2 && argv[1][0]=='/');
    uloop_init();
    struct ubus_context *ctx=ubus_connect(argv[1]);assert(ctx);
    ubus_add_uloop(ctx);
    peers[0]=(struct peer){.obj={.name="hostapd.synthetic-a",.type=&ap_type,.methods=ap_methods,.n_methods=ARRAY_SIZE(ap_methods)},
        .label="A",.mac="02:00:00:00:00:01",.nr="02:00:00:00:01:01",.freq=2462,.channel=11,.op_class=81};
    peers[1]=(struct peer){.obj={.name="hostapd.synthetic-b",.type=&ap_type,.methods=ap_methods,.n_methods=ARRAY_SIZE(ap_methods)},
        .label="B",.mac="02:00:00:00:00:02",.nr="02:00:00:00:01:02",.freq=5180,.channel=36,.op_class=115};
    for(unsigned i=0;i<2;i++) assert(!ubus_add_object(ctx,&peers[i].obj));
    assert(!ubus_add_object(ctx,&ctrl));
    printf("READY %u %u\n",peers[0].obj.id,peers[1].obj.id);fflush(stdout);
    uloop_run();ubus_free(ctx);uloop_done();return 0;
}
