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
    bool held;
    unsigned issued, completed;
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
static void release(struct ubus_context *ctx,struct peer *p,bool ok)
{
    assert(p->held && p->issued==p->completed+1);
    struct blob_buf b={};
    if(ok) {
        assert(!blob_buf_init(&b,0));
        blobmsg_add_u32(&b,"freq",p->freq);
        void *clients=blobmsg_open_table(&b,"clients");
        void *row=blobmsg_open_table(&b,p->mac);
        blobmsg_add_u8(&b,"assoc",1);
        void *rrm=blobmsg_open_array(&b,"rrm");
        blobmsg_add_u32(&b,"",1);blobmsg_close_array(&b,rrm);
        blobmsg_close_table(&b,row);blobmsg_close_table(&b,clients);
        assert(!ubus_send_reply(ctx,&p->pending,b.head));
        blob_buf_free(&b);
    }
    ubus_complete_deferred_request(ctx,&p->pending,ok?0:UBUS_STATUS_UNKNOWN_ERROR);
    p->held=false;++p->completed;
    printf("RELEASE %s %u %s\n",p->label,p->completed,ok?"ok":"error");fflush(stdout);
}
static bool armed;
static int ap_call(struct ubus_context *ctx,struct ubus_object *obj,
    struct ubus_request_data *req,const char *method,struct blob_attr *msg)
{
    struct peer *p=container_of(obj,struct peer,obj);
    struct blob_buf b={};
    record_call(p,method,msg);
    if(!strcmp(method,"get_clients")) {
        assert(!p->held && p->issued==p->completed && p->issued<4);
        ubus_defer_request(ctx,req,&p->pending);
        p->held=true;++p->issued;
        printf("HELD %s %u\n",p->label,p->issued);fflush(stdout);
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
    if(!strcmp(method,"bss_transition_request") && armed) {
        const char *mode=getenv("OBSERVER_DAEMON_REENTRY");
        assert(p==&peers[0] && peers[0].completed==3 && peers[1].issued==3 &&
            peers[1].completed==2 && mode &&
            (!strcmp(mode,"ok") || !strcmp(mode,"error")));
        armed=false;
        release(ctx,&peers[1],!strcmp(mode,"ok"));
        puts("REENTRY THIRD B before BTM reply");fflush(stdout);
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
static int control_call(struct ubus_context *ctx,struct ubus_object *obj,
    struct ubus_request_data *req,const char *method,struct blob_attr *msg)
{
    (void)obj;(void)req;(void)msg;
    if(!strcmp(method,"release_a") || !strcmp(method,"release_b")) {
        struct peer *p=&peers[!strcmp(method,"release_b")];
        assert(p!=&peers[1] || p->issued!=3);
        release(ctx,p,true);
    } else {
        bool first=!strcmp(method,"query_reentry");
        assert(first || !strcmp(method,"query_reentry_fresh"));
        assert(!armed && !peers[0].held);
        if(first) {
            assert(peers[0].completed==3 && peers[1].held && peers[1].issued==3);
            armed=true;
        } else assert(peers[0].completed==4 && peers[1].completed==4);
        struct blob_buf b={};
        assert(!blob_buf_init(&b,0));
        blobmsg_add_string(&b,"address",peers[0].mac);
        blobmsg_add_u8(&b,"dialog-token",first?9:10);
        assert(!ubus_notify(ctx,&peers[0].obj,"bss-transition-query",b.head,-1));
        blob_buf_free(&b);
    }
    return 0;
}
static const struct ubus_method ctrl_methods[]={
    UBUS_METHOD_NOARG("release_a",control_call),
    UBUS_METHOD_NOARG("release_b",control_call),
    UBUS_METHOD_NOARG("query_reentry",control_call),
    UBUS_METHOD_NOARG("query_reentry_fresh",control_call),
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
