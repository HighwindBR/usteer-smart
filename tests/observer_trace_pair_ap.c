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
static int ap_call(struct ubus_context *ctx,struct ubus_object *obj,
    struct ubus_request_data *req,const char *method,struct blob_attr *msg)
{
    struct peer *p=container_of(obj,struct peer,obj);
    struct blob_buf b={};
    record_call(p,method,msg);
    if(!strcmp(method,"get_clients")) {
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
    if(!strcmp(method,"release_a") || !strcmp(method,"release_b")) {
        struct peer *p=&peers[!strcmp(method,"release_b")];
        assert(p->held && !p->released);
        blobmsg_add_u32(&b,"freq",p->freq);
        void *clients=blobmsg_open_table(&b,"clients");
        void *row=blobmsg_open_table(&b,p->mac);
        blobmsg_add_u8(&b,"assoc",1);
        void *rrm=blobmsg_open_array(&b,"rrm");
        blobmsg_add_u32(&b,"",1);blobmsg_close_array(&b,rrm);
        blobmsg_close_table(&b,row);blobmsg_close_table(&b,clients);
        assert(!ubus_send_reply(ctx,&p->pending,b.head));
        ubus_complete_deferred_request(ctx,&p->pending,0);
        p->held=false;p->released=true;
    } else if(!strcmp(method,"deny_probe") || !strcmp(method,"accept_auth") ||
              !strcmp(method,"accept_probe")) {
        assert(peers[0].released && peers[1].released);
        policy_notify(ctx,&peers[0],&b,method);
    } else {
        struct peer *p=&peers[0];
        const char *event;
        assert(p->released);
        blobmsg_add_string(&b,"address",p->mac);
        if(!strcmp(method,"probe_one") || !strcmp(method,"probe_two")) {
            event="probe";
            blobmsg_add_u32(&b,"freq",p->freq);
            blobmsg_add_u32(&b,"signal",(uint32_t)(!strcmp(method,"probe_one")?-62:-63));
        } else if(!strcmp(method,"link_report")) {
            event="link-measurement-report";
            blobmsg_add_u16(&b,"rcpi",100);
            blobmsg_add_u16(&b,"rsni",40);
            blobmsg_add_u16(&b,"dialog-token",1);
        } else {
            assert(!strcmp(method,"query_suppressed") || !strcmp(method,"query_allowed"));
            event="bss-transition-query";
            blobmsg_add_u8(&b,"dialog-token",!strcmp(method,"query_suppressed")?7:9);
        }
        assert(!ubus_notify(ctx,&p->obj,event,b.head,-1));
    }
    blob_buf_free(&b);
    return 0;
}
static const struct ubus_method ctrl_methods[]={
    UBUS_METHOD_NOARG("release_a",control_call),
    UBUS_METHOD_NOARG("release_b",control_call),
    UBUS_METHOD_NOARG("probe_one",control_call),
    UBUS_METHOD_NOARG("probe_two",control_call),
    UBUS_METHOD_NOARG("link_report",control_call),
    UBUS_METHOD_NOARG("query_suppressed",control_call),
    UBUS_METHOD_NOARG("query_allowed",control_call),
    UBUS_METHOD_NOARG("deny_probe",control_call),
    UBUS_METHOD_NOARG("accept_auth",control_call),
    UBUS_METHOD_NOARG("accept_probe",control_call),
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
