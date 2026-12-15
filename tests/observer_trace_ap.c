/* SPDX-License-Identifier: GPL-2.0-only */
/* Real private hostapd-shaped broker object; no wireless device. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <libubus.h>
#include <libubox/blobmsg_json.h>

static unsigned cycles;
/* Only selected by the private laboratory supervisor. */
static enum { KICK_NONE, KICK_OK, KICK_ERROR } kick_mode;
static struct ubus_request_data held;
static int ap_call(struct ubus_context *ctx, struct ubus_object *obj,
    struct ubus_request_data *req, const char *method, struct blob_attr *msg)
{
    struct blob_buf b = {};
    char *json = msg ? blobmsg_format_json(msg, true) : NULL;
    /* Exact received DATA children, excluding the transport root header.
     * JSON is for inspection only; equality also checks the typed bytes. */
    printf("CALL %s %s\n", method, json ? json : "{}");
    printf("BLOB %s ",method);
    if (msg) {
        const unsigned char *bytes=blob_data(msg);
        for (unsigned i=0;i<blob_len(msg);i++) printf("%02x",bytes[i]);
    }
    puts("");
    free(json);
    fflush(stdout);
    assert(!blob_buf_init(&b,0));
    if (!strcmp(method,"get_clients")) {
        unsigned barrier=kick_mode==KICK_NONE?3:2;
        if (++cycles >= barrier) {
            assert(cycles == barrier);
            ubus_defer_request(ctx,req,&held);
            blob_buf_free(&b);
            puts("BARRIER");
            fflush(stdout);
            return 0;
        }
        blobmsg_add_u32(&b,"freq",2462);
        void *clients=blobmsg_open_table(&b,"clients");
        void *row=blobmsg_open_table(&b,"02:00:00:00:00:01");
        blobmsg_add_u8(&b,"assoc",1);
        void *rrm=blobmsg_open_array(&b,"rrm");
        blobmsg_add_u32(&b,"",1);
        blobmsg_close_array(&b,rrm);
        blobmsg_close_table(&b,row);
        blobmsg_close_table(&b,clients);
    } else if (!strcmp(method,"get_status")) {
        if(kick_mode!=KICK_NONE) {
            /* get_clients DATA/STATUS has already been consumed by the
             * daemon. Send a synthetic weak probe before the next policy tick. */
            struct blob_buf event={};
            assert(cycles==1 && !blob_buf_init(&event,0));
            blobmsg_add_string(&event,"address","02:00:00:00:00:01");
            blobmsg_add_u32(&event,"freq",2462);
            blobmsg_add_u32(&event,"signal",(uint32_t)-90);
            assert(!ubus_notify(ctx,obj,"probe",event.head,-1));
            blob_buf_free(&event);
            puts("KICK INPUT weak-probe");fflush(stdout);
        }
        blobmsg_add_string(&b,"ssid","synthetic");
        blobmsg_add_u32(&b,"freq",2462);
        blobmsg_add_u32(&b,"channel",11);
        blobmsg_add_u32(&b,"op_class",81);
        blobmsg_add_u32(&b,"beacon_interval",100);
    } else if (!strcmp(method,"rrm_nr_get_own")) {
        void *v=blobmsg_open_array(&b,"value");
        blobmsg_add_string(&b,"","02:00:00:00:01:01");
        blobmsg_add_string(&b,"","synthetic");
        blobmsg_add_string(&b,"","02000000010100000000510b00");
        blobmsg_close_array(&b,v);
    }
    if(!strcmp(method,"del_client") && kick_mode==KICK_ERROR) {
        blob_buf_free(&b);
        puts("KICK RPC error");fflush(stdout);
        return UBUS_STATUS_UNKNOWN_ERROR;
    }
    assert(!ubus_send_reply(ctx,req,b.head));
    if(!strcmp(method,"del_client") && kick_mode==KICK_OK) {
        puts("KICK RPC success");fflush(stdout);
    }
    blob_buf_free(&b);
    return 0;
}
static const struct ubus_method methods[]={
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
static struct ubus_object_type type=UBUS_OBJECT_TYPE("hostapd.synthetic",methods);
static struct ubus_object ap={.name="hostapd.synthetic",.type=&type,
    .methods=methods,.n_methods=ARRAY_SIZE(methods)};
int main(int argc,char **argv)
{
    assert((argc==2 || argc==3) && argv[1][0]=='/');
    if(argc==3) {
        if(!strcmp(argv[2],"kick-ok")) kick_mode=KICK_OK;
        else if(!strcmp(argv[2],"kick-error")) kick_mode=KICK_ERROR;
        else assert(0);
    }
    uloop_init();
    struct ubus_context *ctx=ubus_connect(argv[1]);
    assert(ctx);
    ubus_add_uloop(ctx);
    assert(!ubus_add_object(ctx,&ap));
    printf("READY %u\n",ap.id);
    fflush(stdout);
    uloop_run();
    ubus_free(ctx);
    uloop_done();
    return 0;
}
