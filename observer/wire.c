/* SPDX-License-Identifier: GPL-2.0-only */
#include "wire.h"
#include <libubox/blobmsg.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

typedef char wire_budget_check[sizeof(((struct obs_wire_response *)0)->payload.bytes)==OBS_RESPONSE_BUDGET?1:-1];

/* Bytewise checks avoid unaligned loads and never derive the received
 * length from an untrusted header. Only the four flat schema keys exist. */
static uint32_t be32(const unsigned char *p)
{
    return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];
}
static bool zeroes(const unsigned char *p,size_t n)
{
    while(n--) if(*p++) return false;
    return true;
}
static bool decimal(const unsigned char *p,size_t n,uint64_t *out)
{
    if(n<2 || n>21 || p[n-1] || p[0]<'1' || p[0]>'9') return false;
    uint64_t value=0;
    for(size_t i=0;i<n-1;++i) {
        if(p[i]<'0' || p[i]>'9') return false;
        unsigned int digit=(unsigned int)(p[i]-'0');
        if(value>(UINT64_MAX-digit)/10u) return false;
        value=value*10u+digit;
    }
    *out=value;
    return true;
}
enum key { K_INSTANCE,K_GENERATION,K_OFFSET,K_LIMIT,K_COUNT };
static const char *const names[K_COUNT]={"instance","generation","offset","limit"};

bool obs_wire_parse(const void *data,size_t len,struct obs_page_request *out)
{
    if(!out) return false;
    memset(out,0,sizeof(*out));
    if(!data || len<4 || len>OBS_WIRE_REQUEST_MAX || (len&3u)) return false;
    const unsigned char *p=data;
    /* root is nonextended id 0, exact extent, including child padding */
    if(be32(p)!=len) return false;
    p+=4; len-=4;
    unsigned int seen=0;
    struct obs_page_request q={0};
    while(len) {
        if(len<4) return false;
        uint32_t header=be32(p);
        size_t raw=header&BLOB_ATTR_LEN_MASK;
        size_t pad=(raw+3u)&~(size_t)3u;
        unsigned int type=(header&BLOB_ATTR_ID_MASK)>>BLOB_ATTR_ID_SHIFT;
        if(!(header&BLOB_ATTR_EXTENDED) || raw<8 || raw>len || pad>len) return false;
        size_t namelen=((size_t)p[4]<<8)|p[5];
        size_t hlen=(2u+namelen+1u+3u)&~(size_t)3u;
        if(!namelen || hlen>raw-4u) return false;
        const unsigned char *name=p+6;
        if(memchr(name,0,namelen) || !zeroes(name+namelen,hlen-2u-namelen) ||
           !zeroes(p+raw,pad-raw)) return false;
        unsigned int k=0;
        while(k<K_COUNT && (strlen(names[k])!=namelen || memcmp(name,names[k],namelen))) ++k;
        if(k==K_COUNT || (seen&(1u<<k))) return false;
        seen|=1u<<k;
        const unsigned char *value=p+4u+hlen;
        size_t n=raw-4u-hlen;
        if(k==K_INSTANCE || k==K_GENERATION) {
            uint64_t v;
            if(type!=BLOBMSG_TYPE_STRING || !decimal(value,n,&v)) return false;
            if(k==K_INSTANCE) q.instance=v; else q.generation=v;
        } else {
            if(type!=BLOBMSG_TYPE_INT32 || n!=4) return false;
            uint32_t v=be32(value);
            if(k==K_OFFSET) {
                if(!v || v>=OBS_SNAPSHOT_ROWS) return false;
                q.offset=v;
            } else {
                if(!v || v>OBS_SNAPSHOT_ROWS) return false;
                q.limit=v; q.limit_present=true;
            }
        }
        p+=pad; len-=pad;
    }
    unsigned int cursor=seen&7u;
    if(cursor && cursor!=7u) return false;
    q.cursor_present=cursor!=0;
    *out=q;
    return true;
}

static bool no_grow(struct blob_buf *b,int needed)
{
    (void)b; (void)needed; return false;
}
static int u64str(struct blob_buf *b,const char *name,uint64_t value)
{
    char decimal_buf[21];
    int n=snprintf(decimal_buf,sizeof(decimal_buf),"%" PRIu64,value);
    if(n<1 || (size_t)n>=sizeof(decimal_buf)) return -1;
    return blobmsg_add_string(b,name,decimal_buf);
}
static const char *const statuses[]={
    [OBS_DEC_INSUFFICIENT]="insufficient",[OBS_DEC_NO_CANDIDATE]="no_candidate",
    [OBS_DEC_STAY]="stay",[OBS_DEC_OBSERVE]="observe",[OBS_DEC_WOULD_CONSIDER]="would_consider"
};
static const char *const reasons[]={
    [OBS_DEC_R_DISABLED]="disabled",[OBS_DEC_R_CONTEXT]="context",[OBS_DEC_R_CLOCK]="clock",
    [OBS_DEC_R_COMPARISON]="comparison",[OBS_DEC_R_NO_CANDIDATE]="no_candidate",
    [OBS_DEC_R_MARGIN]="margin",[OBS_DEC_R_TEMPORAL]="temporal",[OBS_DEC_R_VARIABILITY]="variability",
    [OBS_DEC_R_DWELL]="dwell",[OBS_DEC_R_REPEATED]="repeated",[OBS_DEC_R_UNPAIRED]="unpaired",
    [OBS_DEC_R_DISCONTINUITY]="discontinuity",[OBS_DEC_R_SUSTAINED]="sustained"
};
/* Only called on a successful typed core read. All fields are allowlisted
 * public values, no raw structure/pointer/identity or free text output. */
static bool encode(struct blob_buf *b,const struct obs_page *p)
{
    if(p->schema_version!=OBS_SCHEMA_VERSION || p->algorithm_version!=OBS_ALGORITHM_VERSION ||
       !p->observation_only || !p->instance || !p->generation || !p->validity_ms ||
       p->total>OBS_SNAPSHOT_ROWS || p->count>p->total) return false;
#define ADD(expr) do { if((expr)!=0) return false; } while(0)
    ADD(blobmsg_add_u32(b,"schema_version",p->schema_version));
    ADD(blobmsg_add_u32(b,"algorithm_version",p->algorithm_version));
    ADD(blobmsg_add_u8(b,"observation_only",1));
    ADD(u64str(b,"instance",p->instance));
    ADD(u64str(b,"generation",p->generation));
    ADD(u64str(b,"published_ms",p->published_ms));
    ADD(u64str(b,"validity_ms",p->validity_ms));
    ADD(blobmsg_add_u32(b,"total",p->total));
    ADD(blobmsg_add_u32(b,"count",p->count));
    ADD(blobmsg_add_u8(b,"more",p->more));
    ADD(blobmsg_add_u32(b,"next_offset",p->next_offset));
    void *rows=blobmsg_open_array(b,"rows");
    if(!rows) return false;
    for(unsigned int i=0;i<p->count;++i) {
        const struct obs_public_row *r=&p->rows[i];
        unsigned int status=(unsigned int)r->status,reason=(unsigned int)r->reason;
        if(status>=sizeof(statuses)/sizeof(*statuses) || reason>=sizeof(reasons)/sizeof(*reasons) ||
           !statuses[status] || !reasons[reason]) return false;
        void *row=blobmsg_open_table(b,NULL);
        if(!row) return false;
        ADD(blobmsg_add_u32(b,"row_id",r->row_id));
        ADD(u64str(b,"evaluation_ms",r->evaluation_ms));
        ADD(u64str(b,"validity_ms",r->validity_ms));
        ADD(blobmsg_add_u32(b,"current_frequency",r->current_frequency));
        ADD(blobmsg_add_u32(b,"candidate_frequency",r->candidate_frequency));
        ADD(blobmsg_add_string(b,"status",statuses[status]));
        ADD(blobmsg_add_string(b,"reason",reasons[reason]));
        ADD(blobmsg_add_u32(b,"comparison_reasons",r->comparison_reasons));
        ADD(blobmsg_add_u8(b,"comparison_known",r->comparison_known));
        ADD(blobmsg_add_u32(b,"delta_x4",(uint32_t)r->delta_x4));
        ADD(blobmsg_add_u32(b,"pairs",r->pairs));
        ADD(u64str(b,"sustained_ms",r->sustained_ms));
        blobmsg_close_table(b,row);
    }
    blobmsg_close_array(b,rows);
#undef ADD
    return true;
}
enum obs_snapshot_status obs_wire_read(const struct obs_snapshot_store *s,
    const void *data,size_t len,uint64_t now,bool authorized,size_t capacity,
    struct obs_wire_response *out)
{
    if(!out) return OBS_SNAP_INVALID;
    memset(out,0,sizeof(*out));
    if(!authorized) return OBS_SNAP_DENIED;
    struct obs_page_request q;
    if(!obs_wire_parse(data,len,&q)) return OBS_SNAP_INVALID;
    struct obs_page page;
    enum obs_snapshot_status rc=obs_snapshot_read(s,&q,now,true,&page);
    if(rc!=OBS_SNAP_OK) return rc;
    if(capacity>OBS_RESPONSE_BUDGET) return OBS_SNAP_INVALID;
    /* Aligned fixed backing prevents blob_fill_pad from crossing bound.
     * Never blob_buf_free: memory is caller-owned, not heap. */
    capacity &= ~(size_t)3u;
    struct blob_buf b={.buf=out->payload.bytes,.buflen=(int)capacity,.grow=no_grow};
    if(capacity<4 || blob_buf_init(&b,0) || !encode(&b,&page) ||
       b.head!=(struct blob_attr *)b.buf || blob_pad_len(b.head)>capacity) {
        memset(out,0,sizeof(*out));
        return OBS_SNAP_OVERFLOW;
    }
    out->used=blob_pad_len(b.head);
    return OBS_SNAP_OK;
}
