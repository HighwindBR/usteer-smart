/* SPDX-License-Identifier: GPL-2.0-only */
/* Disposable HTTP ingress experiment. The unmodified wire parser rejects
 * the gateway's added session field. A second test-only path verifies
 * the actual rpcd ACL and strips exactly that field to reveal information
 * already lost by JSON conversion. Neither path is production design. */
#include "../observer/wire.h"
#include <libubus.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct obs_snapshot_store store;
static struct obs_wire_response reply;
static struct ubus_context *authority;
static bool compatible;
static uint64_t fixture_now=10000;
static bool allowed;
static unsigned int access_data;
static const char object_name[]="observer.http.fixture";
static void access_cb(struct ubus_request *req,int type,struct blob_attr *msg)
{
    (void)req; (void)type;
    struct blob_attr *cur;
    size_t rem;
    ++access_data;
    blobmsg_for_each_attr(cur,msg,rem) {
        if(blobmsg_check_attr_len(cur,true,rem) &&
           !strcmp(blobmsg_name(cur),"access") && blobmsg_type(cur)==BLOBMSG_TYPE_BOOL)
            allowed=blobmsg_get_u8(cur)==1;
    }
}
static bool session_access(const char *sid)
{
    uint32_t id;
    struct blob_buf b={0};
    allowed=false; access_data=0;
    if(ubus_lookup_id(authority,"session",&id) || blob_buf_init(&b,0)) return false;
    int rc=blobmsg_add_string(&b,"ubus_rpc_session",sid) ||
        blobmsg_add_string(&b,"scope","ubus") ||
        blobmsg_add_string(&b,"object",object_name) ||
        blobmsg_add_string(&b,"function","get_observer");
    if(!rc) rc=ubus_invoke(authority,id,"access",b.head,access_cb,NULL,1000);
    blob_buf_free(&b);
    return !rc && access_data==1 && allowed;
}
static bool sid_valid(const char *s,size_t n)
{
    if(n!=33 || s[32]) return false;
    for(unsigned int i=0;i<32;++i)
        if(!((s[i]>='0'&&s[i]<='9')||(s[i]>='a'&&s[i]<='f'))) return false;
    return true;
}
static int get(struct ubus_context *ctx,struct ubus_object *obj,
    struct ubus_request_data *req,const char *method,struct blob_attr *msg)
{
    (void)obj; (void)method;
    puts("HTTP_GET");
    if(!msg || blob_is_extended(msg) || blob_id(msg)!=UBUS_ATTR_DATA) return UBUS_STATUS_INVALID_ARGUMENT;
    size_t len=blob_raw_len(msg);
    if(len<4 || len>OBS_WIRE_REQUEST_MAX || (len&3u)) return UBUS_STATUS_INVALID_ARGUMENT;
    unsigned char root[OBS_WIRE_REQUEST_MAX]={0};
    memcpy(root,msg,len); root[0]=0;
    if(compatible) {
        /* The private gateway appends one final session field. Retain all
         * preceding raw bytes, including duplicates, for strict parser.
         * No generic blobmsg_parse or reconstruction of request fields. */
        struct blob_attr *cur;
        size_t rem,cut=0;
        const char *sid=NULL;
        blobmsg_for_each_attr(cur,msg,rem) {
            if(!blobmsg_check_attr_len(cur,true,rem)) return UBUS_STATUS_INVALID_ARGUMENT;
            if(!strcmp(blobmsg_name(cur),"ubus_rpc_session")) {
                const struct blobmsg_hdr *hdr=blob_data(cur);
                if(sid || blobmsg_namelen(hdr)!=strlen("ubus_rpc_session") ||
                   blobmsg_type(cur)!=BLOBMSG_TYPE_STRING || blob_pad_len(cur)!=rem)
                    return UBUS_STATUS_INVALID_ARGUMENT;
                sid=blobmsg_data(cur);
                if(!sid_valid(sid,blobmsg_data_len(cur))) return UBUS_STATUS_INVALID_ARGUMENT;
                cut=(size_t)((const unsigned char *)cur-(const unsigned char *)msg);
            }
        }
        if(rem || !sid || !cut || !session_access(sid)) return UBUS_STATUS_PERMISSION_DENIED;
        len=cut;
        root[0]=0; root[1]=0; root[2]=(unsigned char)(len>>8); root[3]=(unsigned char)len;
    }
    enum obs_snapshot_status rc=obs_wire_read(&store,root,len,fixture_now,true,OBS_RESPONSE_BUDGET,&reply);
    if(rc!=OBS_SNAP_OK) {
        assert(!reply.used);
        return rc==OBS_SNAP_INVALID?UBUS_STATUS_INVALID_ARGUMENT:UBUS_STATUS_NO_DATA;
    }
    return ubus_send_reply(ctx,req,(struct blob_attr *)reply.payload.bytes);
}
static int probe(struct ubus_context *ctx,struct ubus_object *obj,
    struct ubus_request_data *req,const char *method,struct blob_attr *msg)
{
    (void)ctx; (void)obj; (void)req; (void)method; (void)msg;
    puts("HTTP_PROBE");
    return 0;
}
static const struct ubus_method methods[]={UBUS_METHOD_NOARG("get_observer",get),UBUS_METHOD_NOARG("probe",probe)};
static struct ubus_object_type type=UBUS_OBJECT_TYPE("observer.http.fixture",methods);
static struct ubus_object object={.name=object_name,.type=&type,.methods=methods,.n_methods=ARRAY_SIZE(methods)};
int main(int argc,char **argv)
{
    assert(argc==3);
    setvbuf(stdout,NULL,_IONBF,0);
    compatible=strcmp(argv[2],"strict")!=0;
    assert(compatible?(!strcmp(argv[2],"synthetic")||!strcmp(argv[2],"unavailable")||
        !strcmp(argv[2],"full")):true);
    assert(obs_snapshot_init(&store,UINT64_MAX)==OBS_SNAP_OK);
    if(!strcmp(argv[2],"full")) {
        /* Synthetic extreme values for wire-size stress only, not RF
         * evidence or realistic duration. Typed core validates projection. */
        fixture_now=UINT64_MAX-6000u;
        store.generation=UINT64_MAX-2u;
        struct obs_publish p={.context_generation=1,.now_ms=fixture_now,
            .complete=true,.count=OBS_SNAPSHOT_ROWS};
        for(unsigned int i=0;i<p.count;++i)
            p.rows[i]=(struct obs_publish_row){.association_key=i+1u,.context_generation=1,
                .evaluation_ms=fixture_now,.validity_ms=UINT64_MAX,.current_frequency=2462,
                .candidate_frequency=5745,.decision={.status=OBS_DEC_WOULD_CONSIDER,
                    .reason=OBS_DEC_R_SUSTAINED,.candidate_id=i+100u,.delta_x4=508,
                    .pairs=OBS_PAIR_MIN,.sustained_ms=fixture_now-1000u}};
        assert(obs_snapshot_publish(&store,&p)==OBS_SNAP_OK);
    } else if(strcmp(argv[2],"unavailable")) {
        struct obs_publish p={.context_generation=1,.now_ms=10000,.complete=true,.count=2,
            .rows={
                {.association_key=1,.context_generation=1,.evaluation_ms=10000,.validity_ms=5000,
                 .current_frequency=2462,.decision={.status=OBS_DEC_INSUFFICIENT,.reason=OBS_DEC_R_CONTEXT}},
                {.association_key=2,.context_generation=1,.evaluation_ms=10000,.validity_ms=5000,
                 .current_frequency=5745,.decision={.status=OBS_DEC_INSUFFICIENT,.reason=OBS_DEC_R_CONTEXT}}}};
        assert(obs_snapshot_publish(&store,&p)==OBS_SNAP_OK);
    }
    struct obs_snapshot_store before=store;
    assert(!uloop_init());
    struct ubus_context *ctx=ubus_connect(argv[1]);
    authority=ubus_connect(argv[1]);
    assert(ctx && authority);
    ubus_add_uloop(ctx);
    assert(!ubus_add_object(ctx,&object));
    printf("HTTP_READY %u\n",object.id);
    uloop_run();
    assert(!memcmp(&before,&store,sizeof(store)));
    ubus_free(authority); ubus_free(ctx); uloop_done();
    return 0;
}
