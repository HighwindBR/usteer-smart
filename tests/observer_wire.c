/* SPDX-License-Identifier: GPL-2.0-only */
#include "../observer/wire.h"
#include <libubox/blobmsg_json.h>
#include <json-c/json.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct blob_buf req;
static struct obs_snapshot_store store,saved;
static struct obs_publish pub;
static struct obs_wire_response reply,first;
static struct obs_page_request q;
static const struct obs_page_request zero_q;
static const struct obs_wire_response zero_reply;
static void reset(void) { assert(!blob_buf_init(&req,0)); }
static void str(const char *k,const char *v) { assert(!blobmsg_add_string(&req,k,v)); }
static void num(const char *k,uint32_t v) { assert(!blobmsg_add_u32(&req,k,v)); }
static size_t length(void) { return blob_pad_len(req.head); }
static void parse(bool ok)
{
    memset(&q,0xa5,sizeof(q));
    assert(obs_wire_parse(req.head,length(),&q)==ok);
    if(!ok) assert(!memcmp(&q,&zero_q,sizeof(q)));
}
static void cursor(const char *instance,const char *gen,uint32_t offset)
{
    reset(); str("instance",instance); str("generation",gen); num("offset",offset);
}
static void setup(unsigned int count)
{
    memset(&store,0,sizeof(store)); memset(&pub,0,sizeof(pub));
    assert(obs_snapshot_init(&store,UINT64_MAX)==OBS_SNAP_OK);
    store.generation=UINT64_MAX-2u;
    pub=(struct obs_publish){.context_generation=1,.now_ms=UINT64_MAX-6000u,.complete=true,.count=count};
    for(unsigned int i=0;i<count;++i)
        pub.rows[i]=(struct obs_publish_row){
            .association_key=UINT64_C(9876543210123456789)+i,.context_generation=1,
            .evaluation_ms=pub.now_ms,.validity_ms=5000,.current_frequency=2462,.candidate_frequency=5745,
            .decision={.status=OBS_DEC_STAY,.reason=OBS_DEC_R_MARGIN,
                .candidate_id=UINT64_C(8765432101234567890)+i,.delta_x4=-508}};
    assert(obs_snapshot_publish(&store,&pub)==OBS_SNAP_OK);
}
static void read_status(enum obs_snapshot_status expected,uint64_t now,bool authorized,size_t cap)
{
    memset(&reply,0xa5,sizeof(reply));
    assert(obs_wire_read(&store,req.head,length(),now,authorized,cap,&reply)==expected);
    if(expected!=OBS_SNAP_OK) assert(!memcmp(&reply,&zero_reply,sizeof(reply)));
}
static struct json_object *json(void)
{
    assert(reply.used && reply.used<=OBS_RESPONSE_BUDGET);
    struct blob_attr *head=(struct blob_attr *)reply.payload.bytes;
    assert(blob_pad_len(head)==reply.used);
    char *raw=blobmsg_format_json(head,true);
    assert(raw && strlen(raw)<OBS_RESPONSE_BUDGET);
    assert(!strstr(raw,"9876543210123456789") && !strstr(raw,"8765432101234567890"));
    struct json_object *o=json_tokener_parse(raw);
    free(raw); assert(o && json_object_is_type(o,json_type_object));
    return o;
}
static struct json_object *field(struct json_object *o,const char *name,enum json_type type)
{
    struct json_object *v=NULL;
    assert(json_object_object_get_ex(o,name,&v) && json_object_is_type(v,type));
    return v;
}
static void string_eq(struct json_object *o,const char *name,const char *value)
{
    assert(!strcmp(json_object_get_string(field(o,name,json_type_string)),value));
}
static int64_t integer(struct json_object *o,const char *name)
{
    return json_object_get_int64(field(o,name,json_type_int));
}
static void malformed(void)
{
    reset(); parse(true); assert(!q.limit_present && !q.cursor_present);
    reset(); num("limit",1); parse(true); assert(q.limit==1 && q.limit_present);
    cursor("18446744073709551615","9007199254740993",31); num("limit",32); parse(true);
    assert(q.instance==UINT64_MAX && q.generation==UINT64_C(9007199254740993) && q.offset==31);
    puts("PASS wire canonical u64 max and above JS safe integer, first page and full cursor");
    const char *bad[]={"","0","00","01","-1","+1"," 1","1 ","1e3","1.0","18446744073709551616","123456789012345678901","１"};
    for(unsigned int i=0;i<sizeof(bad)/sizeof(*bad);++i) {
        cursor(bad[i],"1",1); parse(false);
        cursor("1",bad[i],1); parse(false);
    }
    reset(); assert(!blobmsg_add_u64(&req,"instance",1)); str("generation","1"); num("offset",1); parse(false);
    reset(); str("limit","1"); parse(false);
    reset(); assert(!blobmsg_add_u8(&req,"limit",1)); parse(false);
    reset(); num("limit",0); parse(false); reset(); num("limit",33); parse(false);
    reset(); num("limit",UINT32_MAX); parse(false);
    puts("PASS wire rejects noncanonical decimal, overflow, wrong numeric types and bounds");
    reset(); str("instance","1"); parse(false);
    reset(); num("offset",1); parse(false);
    cursor("1","1",0); parse(false); cursor("1","1",32); parse(false);
    cursor("1","1",1); str("instance","1"); parse(false);
    cursor("1","1",1); num("limit",1); num("limit",2); parse(false);
    reset(); num("authorized",1); parse(false);
    reset(); num("now_ms",1); parse(false);
    reset(); void *nested=blobmsg_open_table(&req,"cursor"); assert(nested); blobmsg_close_table(&req,nested); parse(false);
    puts("PASS wire duplicate/unknown/auth/clock/nested fields and partial cursor rejected");
    reset(); const char hidden[]={'1',0,'2',0};
    assert(!blobmsg_add_field(&req,BLOBMSG_TYPE_STRING,"instance",hidden,sizeof(hidden)));
    str("generation","1"); num("offset",1); parse(false);
    reset(); num("limitX",1);
    unsigned char *raw=(unsigned char *)req.head;
    raw[6+4+5]=0; /* name limitX has embedded NUL before declared end */
    parse(false);
    reset(); num("limit",1);
    unsigned char shifted[OBS_WIRE_REQUEST_MAX+1];
    memcpy(shifted+1,req.head,length());
    assert(obs_wire_parse(shifted+1,length(),&q) && q.limit==1);
    for(size_t i=0;i<length();++i) {
        unsigned char *truncated=malloc(i?i:1);
        assert(truncated); memcpy(truncated,req.head,i);
        assert(!obs_wire_parse(truncated,i,&q) && !memcmp(&q,&zero_q,sizeof(q)));
        free(truncated);
    }
    assert(!obs_wire_parse(req.head,length()+4,&q));
    assert(!obs_wire_parse(NULL,4,&q));
    reset(); num("limit",1); raw=(unsigned char *)req.head;
    raw[4+3]=1; parse(false); /* impossible child length */
    reset(); num("limit",1); raw=(unsigned char *)req.head;
    raw[4]&=0x7f; parse(false); /* nonextended */
    reset(); num("limit",1); raw=(unsigned char *)req.head;
    raw[0]=1; parse(false); /* wrong root id */
    reset(); num("limit",1); raw=(unsigned char *)req.head;
    raw[4+4]=0xff; raw[4+5]=0xff; parse(false);
    puts("PASS wire raw truncation embedded NUL invalid headers and unaligned input checked");
    /* Exact-size allocations exercise parser bounds on deterministic malformed bytes. */
    uint32_t seed=UINT32_C(0x1a2b3c4d);
    for(unsigned int i=0;i<10000;++i) {
        size_t n=i%257u;
        unsigned char *v=malloc(n?n:1); assert(v);
        for(size_t j=0;j<n;++j) { seed=seed*1664525u+1013904223u; v[j]=(unsigned char)(seed>>24); }
        if(n>=4) { v[0]=0; v[1]=0; v[2]=(unsigned char)(n>>8); v[3]=(unsigned char)n; }
        bool ok=obs_wire_parse(v,n,&q);
        if(!ok) assert(!memcmp(&q,&zero_q,sizeof(q)));
        free(v);
    }
    puts("PASS wire deterministic 10000 raw malformed inputs under sanitizers");
}
int main(void)
{
    malformed();
    setup(32); saved=store; reset();
    read_status(OBS_SNAP_OK,pub.now_ms,true,OBS_RESPONSE_BUDGET);
    first=reply;
    struct json_object *o=json();
    assert(json_object_object_length(o)==12);
    string_eq(o,"instance","18446744073709551615");
    string_eq(o,"generation","18446744073709551614");
    string_eq(o,"published_ms","18446744073709545615");
    string_eq(o,"validity_ms","5000");
    assert(integer(o,"schema_version")==1 && integer(o,"algorithm_version")==1 &&
        integer(o,"count")==16 && integer(o,"total")==32 && integer(o,"next_offset")==16);
    assert(json_object_get_boolean(field(o,"observation_only",json_type_boolean)) &&
        json_object_get_boolean(field(o,"more",json_type_boolean)));
    struct json_object *rows=field(o,"rows",json_type_array);
    assert(json_object_array_length(rows)==16);
    struct json_object *r=json_object_array_get_idx(rows,0);
    assert(json_object_object_length(r)==12 && integer(r,"row_id")==1 && integer(r,"delta_x4")==-508);
    string_eq(r,"status","stay"); string_eq(r,"reason","margin");
    string_eq(r,"evaluation_ms","18446744073709545615");
    string_eq(r,"validity_ms","5000"); string_eq(r,"sustained_ms","0");
    json_object_put(o);
    for(unsigned int i=0;i<1000;++i) {
        read_status(OBS_SNAP_OK,pub.now_ms+1,true,OBS_RESPONSE_BUDGET);
        assert(!memcmp(&reply,&first,sizeof(reply)));
    }
    assert(!memcmp(&store,&saved,sizeof(store)));
    cursor("18446744073709551615","18446744073709551614",16);
    read_status(OBS_SNAP_OK,pub.now_ms+2,true,OBS_RESPONSE_BUDGET);
    o=json(); rows=field(o,"rows",json_type_array);
    assert(json_object_array_length(rows)==16 && integer(json_object_array_get_idx(rows,0),"row_id")==17 &&
        !json_object_get_boolean(field(o,"more",json_type_boolean)) && !integer(o,"next_offset"));
    json_object_put(o);
    puts("PASS wire actual blobmsg JSON lossless uint64 signed delta allowlisted projection and immutable pagination");
    reset(); num("limit",32);
    read_status(OBS_SNAP_OK,pub.now_ms,true,OBS_RESPONSE_BUDGET);
    size_t full=reply.used;
    o=json(); assert(integer(o,"count")==32 && json_object_array_length(field(o,"rows",json_type_array))==32);
    json_object_put(o);
    for(size_t cap=0;cap<full;cap+=4)
        read_status(OBS_SNAP_OVERFLOW,pub.now_ms,true,cap);
    read_status(OBS_SNAP_OK,pub.now_ms,true,full);
    assert(reply.used==full);
    read_status(OBS_SNAP_INVALID,pub.now_ms,true,OBS_RESPONSE_BUDGET+1u);
    assert(!memcmp(&store,&saved,sizeof(store)));
    printf("PASS wire fixed response capacity all-or-error through each aligned cutoff; full blob bytes=%zu\n",full);
    cursor("18446744073709551615","18446744073709551614",16);
    pub.now_ms++; assert(obs_snapshot_publish(&store,&pub)==OBS_SNAP_OK);
    read_status(OBS_SNAP_RETRY,pub.now_ms,true,OBS_RESPONSE_BUDGET);
    reset(); read_status(OBS_SNAP_EXPIRED,pub.rows[0].evaluation_ms+5000,true,OBS_RESPONSE_BUDGET);
    read_status(OBS_SNAP_CLOCK,pub.now_ms-1,true,OBS_RESPONSE_BUDGET);
    assert(obs_snapshot_invalidate(&store,2,pub.now_ms+1)==OBS_SNAP_OVERFLOW);
    read_status(OBS_SNAP_UNAVAILABLE,pub.now_ms+1,true,OBS_RESPONSE_BUDGET);
    assert(obs_wire_read(NULL,NULL,SIZE_MAX,0,false,0,&reply)==OBS_SNAP_DENIED &&
        !memcmp(&reply,&zero_reply,sizeof(reply)));
    setup(0); reset(); read_status(OBS_SNAP_OK,pub.now_ms,true,OBS_RESPONSE_BUDGET);
    o=json(); assert(integer(o,"count")==0 && json_object_array_length(field(o,"rows",json_type_array))==0);
    json_object_put(o);
    puts("PASS wire stale cursor expiry clock unavailable deny-before-parse and valid empty page");
    blob_buf_free(&req);
    return 0;
}
