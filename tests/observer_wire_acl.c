/* SPDX-License-Identifier: GPL-2.0-only */
/* Disposable private broker fixture, never a daemon endpoint. The broker
 * enforces SO_PEERCRED method ACL; the service has no credential parser
 * and trusts ONLY that fixture boundary. Synthetic page or unavailable
 * selected locally at startup, never by a request. */
#include "../observer/wire.h"
#include <libubus.h>
#include <libubox/blobmsg_json.h>
#include <json-c/json.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static struct obs_snapshot_store store;
static struct obs_wire_response response;
static const uint64_t fixture_now=10000;
static int get_observer(struct ubus_context *ctx,struct ubus_object *obj,
    struct ubus_request_data *req,const char *method,struct blob_attr *msg)
{
    (void)obj; (void)method;
    puts("GET");
    /* Pinned libubus delivers the validated outer UBUS_ATTR_DATA
     * attribute, not the caller's id-0 blob. Use its validated extent
     * and normalize ONLY the root id in a bounded private copy. */
    if(!msg || blob_is_extended(msg) || blob_id(msg)!=UBUS_ATTR_DATA)
        return UBUS_STATUS_INVALID_ARGUMENT;
    size_t n=blob_raw_len(msg);
    if(n<4 || n>OBS_WIRE_REQUEST_MAX || (n&3u)) return UBUS_STATUS_INVALID_ARGUMENT;
    unsigned char root[OBS_WIRE_REQUEST_MAX];
    memcpy(root,msg,n); root[0]=0;
    enum obs_snapshot_status rc=obs_wire_read(&store,root,n,fixture_now,true,
        OBS_RESPONSE_BUDGET,&response);
    if(rc!=OBS_SNAP_OK) {
        assert(!response.used);
        return rc==OBS_SNAP_INVALID?UBUS_STATUS_INVALID_ARGUMENT:UBUS_STATUS_NO_DATA;
    }
    return ubus_send_reply(ctx,req,(struct blob_attr *)response.payload.bytes);
}
static int probe(struct ubus_context *ctx,struct ubus_object *obj,
    struct ubus_request_data *req,const char *method,struct blob_attr *msg)
{
    (void)ctx; (void)obj; (void)req; (void)method; (void)msg;
    puts("PROBE");
    return UBUS_STATUS_OK; /* harmless positive method-existence control */
}
static const struct ubus_method methods[]={
    UBUS_METHOD_NOARG("get_observer",get_observer),
    UBUS_METHOD_NOARG("probe",probe),
};
static struct ubus_object_type type=UBUS_OBJECT_TYPE("observer.lab.fixture",methods);
static struct ubus_object object={
    .name="observer.lab.fixture",.type=&type,.methods=methods,.n_methods=ARRAY_SIZE(methods)
};
static void server(const char *socket,bool synthetic)
{
    assert(obs_snapshot_init(&store,UINT64_MAX)==OBS_SNAP_OK);
    if(synthetic) {
        struct obs_publish p={.context_generation=1,.now_ms=fixture_now,.complete=true,.count=1,
            .rows={{.association_key=123456789,.context_generation=1,.evaluation_ms=fixture_now,
                .validity_ms=5000,.current_frequency=2462,
                .decision={.status=OBS_DEC_INSUFFICIENT,.reason=OBS_DEC_R_CONTEXT}}}};
        assert(obs_snapshot_publish(&store,&p)==OBS_SNAP_OK);
    }
    struct obs_snapshot_store before=store;
    assert(!uloop_init());
    struct ubus_context *ctx=ubus_connect(socket);
    assert(ctx);
    ubus_add_uloop(ctx);
    assert(!ubus_add_object(ctx,&object));
    printf("READY %u\n",object.id);
    uloop_run();
    assert(!memcmp(&before,&store,sizeof(store)));
    ubus_free(ctx); uloop_done();
}
static unsigned int data_count;
static void data_cb(struct ubus_request *req,int type,struct blob_attr *msg)
{
    (void)req; (void)type;
    ++data_count;
    char *json=blobmsg_format_json(msg,true);
    assert(json);
    struct json_object *o=json_tokener_parse(json),*v=NULL;
    assert(o && json_object_object_get_ex(o,"instance",&v) &&
        json_object_is_type(v,json_type_string) &&
        !strcmp(json_object_get_string(v),"18446744073709551615"));
    assert(json_object_object_get_ex(o,"count",&v) && json_object_get_int(v)==1);
    assert(json_object_object_get_ex(o,"observation_only",&v) && json_object_get_boolean(v));
    json_object_put(o); free(json);
}
int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);
    if(argc==4 && !strcmp(argv[1],"server")) {
        assert(!strcmp(argv[3],"synthetic") || !strcmp(argv[3],"unavailable"));
        server(argv[2],!strcmp(argv[3],"synthetic"));
        return 0;
    }
    assert(argc==7 && !strcmp(argv[1],"client"));
    uint32_t id=(uint32_t)strtoul(argv[3],NULL,10);
    const char *method=argv[4],*variant=argv[5],*expected=argv[6];
    struct ubus_context *ctx=ubus_connect(argv[2]);
    assert(ctx && id);
    struct blob_buf req={0};
    assert(!blob_buf_init(&req,0));
    if(!strcmp(variant,"duplicate")) {
        assert(!blobmsg_add_u32(&req,"limit",1));
        assert(!blobmsg_add_u32(&req,"limit",2));
    } else if(!strcmp(variant,"spoof")) {
        assert(!blobmsg_add_u8(&req,"authorized",1));
    } else assert(!strcmp(variant,"empty"));
    int rc=ubus_invoke(ctx,id,method,req.head,data_cb,NULL,2000);
    int want=UBUS_STATUS_OK;
    if(!strcmp(expected,"denied")) want=UBUS_STATUS_PERMISSION_DENIED;
    else if(!strcmp(expected,"invalid")) want=UBUS_STATUS_INVALID_ARGUMENT;
    else if(!strcmp(expected,"unavailable")) want=UBUS_STATUS_NO_DATA;
    else assert(!strcmp(expected,"data") || !strcmp(expected,"probe"));
    printf("client %s %s status=%d expected=%d DATA=%u\n",method,variant,rc,want,data_count);
    assert(rc==want && data_count==(!strcmp(expected,"data")?1u:0u));
    blob_buf_free(&req); ubus_free(ctx);
    return 0;
}
