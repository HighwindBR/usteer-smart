/* SPDX-License-Identifier: GPL-2.0-only */
/* Standalone synthetic producer/metadata collector. Not linked to usteer.
 * Explicit private Unix socket only, no RF, no subscriptions or authority. */
#include <assert.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/resource.h>
#include <unistd.h>
#include <libubus.h>
#include <libubox/blobmsg.h>

enum { MAX_AP=16, MAX_ITEM=4096, MAX_PAYLOAD=65536 };
static struct ubus_context *bus;
static struct ubus_object aps[3];
static const char *const names[]={"hostapd.lab_a","hostapd.lab_b","hostapd.lab_c"};
static const char *const macs[]={"02:00:00:00:00:0a","02:00:00:00:00:0b","02:00:00:00:00:0c"};
static const uint32_t freqs[]={2412,5180,5200};
static bool disabled;
static int serve(struct ubus_context *ctx,struct ubus_object *obj,
    struct ubus_request_data *req,const char *method,struct blob_attr *msg)
{
    assert(!strcmp(method,"get_status"));
    /* Only empty arguments permitted; synthetic producer logs call count. */
    if(msg && blob_len(msg)) return UBUS_STATUS_INVALID_ARGUMENT;
    size_t i=(size_t)(obj-aps);
    assert(i<3);
    fprintf(stderr,"GET %s {}\n",names[i]);
    struct blob_buf b={};
    assert(!blob_buf_init(&b,0));
    assert(!blobmsg_add_string(&b,"status",i==0 && disabled?"DISABLED":"ENABLED"));
    assert(!blobmsg_add_string(&b,"bssid",macs[i]));
    assert(!blobmsg_add_u32(&b,"freq",freqs[i]));
    int rc=ubus_send_reply(ctx,req,b.head);
    blob_buf_free(&b);
    return rc;
}
static const struct ubus_method methods[]={UBUS_METHOD_NOARG("get_status",serve)};
static struct ubus_object_type objtype=UBUS_OBJECT_TYPE("lab.synthetic.ap",methods);
static void add(size_t i)
{
    assert(!aps[i].id);
    aps[i]=(struct ubus_object){.name=names[i],.type=&objtype,
        .methods=methods,.n_methods=ARRAY_SIZE(methods)};
    assert(!ubus_add_object(bus,&aps[i]) && aps[i].id);
}
static void remove_ap(size_t i)
{
    assert(aps[i].id);
    assert(!ubus_remove_object(bus,&aps[i]) && !aps[i].id);
}
static void control_cb(struct uloop_fd *fd,unsigned int events)
{
    (void)events;
    char cmd;
    if(read(fd->fd,&cmd,1)!=1){uloop_end();return;}
    switch(cmd){
    case '+': add(2); break;
    case '-': remove_ap(2); break;
    case 'R': remove_ap(0); add(0); break;
    case 'D': disabled=true; break;
    case 'E': disabled=false; break;
    default: assert(0);
    }
    printf("ACK %c %" PRIu32 " %" PRIu32 " %" PRIu32 "\n",cmd,aps[0].id,aps[1].id,aps[2].id);
    fflush(stdout);
}
static void server(void)
{
    add(0); add(1);
    struct uloop_fd control={.fd=STDIN_FILENO,.cb=control_cb};
    assert(!uloop_fd_add(&control,ULOOP_READ));
    puts("READY"); fflush(stdout);
    uloop_run();
    uloop_fd_delete(&control);
}
struct entry {
    char path[64],bssid[18],status[9];
    uint32_t id,type,freq;
};
struct scan {
    struct entry ap[MAX_AP];
    size_t count,bytes;
    bool invalid;
};
static bool path_ok(const char *s)
{
    if(!s || strncmp(s,"hostapd.",8) || !s[8] || strlen(s)>=64) return false;
    for(const char *p=s+8;*p;p++)
        if(!((*p>='a'&&*p<='z')||(*p>='A'&&*p<='Z')||(*p>='0'&&*p<='9')||*p=='_'||*p=='-')) return false;
    return true;
}
static void lookup_cb(struct ubus_context *ctx,struct ubus_object_data *obj,void *priv)
{
    (void)ctx;
    struct scan *s=priv;
    if(s->invalid)return;
    if(!obj || !path_ok(obj->path) || !obj->id || !obj->type_id || !obj->signature ||
        s->count>=MAX_AP){s->invalid=true;return;}
    size_t len=blob_raw_len(obj->signature);
    if(len<sizeof(struct blob_attr)||len>MAX_ITEM||s->bytes+len>MAX_PAYLOAD){s->invalid=true;return;}
    /* Exact synthetic method signature only. This is not raw ubus wire validation:
     * libubus may have discarded malformed LOOKUP DATA before invoking us. */
    struct blob_attr *a;
    size_t rem;
    unsigned seen=0;
    blobmsg_for_each_attr(a,obj->signature,rem){
        if(!blobmsg_check_attr_len(a,true,rem)||strcmp(blobmsg_name(a),"get_status")||
           blobmsg_type(a)!=BLOBMSG_TYPE_TABLE||blobmsg_data_len(a)!=0||++seen!=1){s->invalid=true;return;}
    }
    if(rem||seen!=1){s->invalid=true;return;}
    for(size_t i=0;i<s->count;i++)
        if(s->ap[i].id==obj->id||!strcmp(s->ap[i].path,obj->path)){s->invalid=true;return;}
    struct entry *e=&s->ap[s->count++];
    strcpy(e->path,obj->path);e->id=obj->id;e->type=obj->type_id;s->bytes+=len;
}
static int entry_cmp(const void *a,const void *b)
{
    return strcmp(((const struct entry *)a)->path,((const struct entry *)b)->path);
}
static bool scan(struct scan *s)
{
    int rc=ubus_lookup(bus,"hostapd.*",lookup_cb,s);
    if(rc||s->invalid||!s->count){fprintf(stderr,"LOOKUP rc=%d invalid=%d count=%zu\n",rc,s->invalid,s->count);return false;}
    qsort(s->ap,s->count,sizeof(s->ap[0]),entry_cmp);
    return true;
}
struct reply { struct entry *e; size_t bytes; unsigned count; bool invalid; };
static bool copy_string(struct blob_attr *a,char *dst,size_t max)
{
    if(blobmsg_type(a)!=BLOBMSG_TYPE_STRING) return false;
    size_t n=blobmsg_data_len(a);
    const char *v=blobmsg_data(a);
    if(!n||n>max||v[n-1]!='\0'||memchr(v,'\0',n-1))return false;
    memcpy(dst,v,n);
    return true;
}
static bool valid_mac(const char *s)
{
    if(strlen(s)!=17 || !strcmp(s,"00:00:00:00:00:00"))return false;
    for(size_t i=0;i<17;i++){
        if(i%3==2){if(s[i]!=':')return false;}
        else if(!((s[i]>='0'&&s[i]<='9')||(s[i]>='a'&&s[i]<='f')))return false;
    }
    return true;
}
static void status_cb(struct ubus_request *req,int type,struct blob_attr *msg)
{
    (void)type;
    struct reply *p=req->priv;
    if(++p->count!=1||!msg){p->invalid=true;return;}
    size_t n=blob_raw_len(msg);
    if(n<sizeof(struct blob_attr)||n>MAX_ITEM){p->invalid=true;return;}
    p->bytes=n;
    struct blob_attr *a;
    size_t rem;
    unsigned fields=0;
    blobmsg_for_each_attr(a,msg,rem){
        if(!blobmsg_check_attr_len(a,true,rem)){p->invalid=true;return;}
        const char *key=blobmsg_name(a);
        unsigned bit=0;
        bool ok=false;
        if(!strcmp(key,"status")){
            bit=1;ok=copy_string(a,p->e->status,sizeof(p->e->status))&&
                (!strcmp(p->e->status,"ENABLED")||!strcmp(p->e->status,"DISABLED"));
        }else if(!strcmp(key,"bssid")){
            bit=2;ok=copy_string(a,p->e->bssid,sizeof(p->e->bssid))&&valid_mac(p->e->bssid);
        }else if(!strcmp(key,"freq")){
            bit=4;ok=blobmsg_type(a)==BLOBMSG_TYPE_INT32;
            if(ok){p->e->freq=blobmsg_get_u32(a);ok=p->e->freq>=2300&&p->e->freq<=7200;}
        }
        if(!ok||!bit||(fields&bit)){p->invalid=true;return;}
        fields|=bit;
    }
    if(rem||fields!=7)p->invalid=true;
}
static uint64_t micros(void)
{
    struct timespec ts;
    assert(!clock_gettime(CLOCK_MONOTONIC,&ts));
    return (uint64_t)ts.tv_sec*1000000+(uint64_t)ts.tv_nsec/1000;
}
static unsigned hwm(void)
{
    FILE *f=fopen("/proc/self/status","r");
    assert(f);
    char line[256];unsigned value=0;
    while(fgets(line,sizeof(line),f))if(sscanf(line,"VmHWM: %u kB",&value)==1)break;
    fclose(f);assert(value);return value;
}
static int collect(uint64_t start)
{
    struct scan before={},after={};
    if(!scan(&before))return 2;
    size_t bytes=before.bytes;
    struct blob_buf b={};
    assert(!blob_buf_init(&b,0));
    for(size_t i=0;i<before.count;i++){
        struct reply p={.e=&before.ap[i]};
        /* Known numeric object ID, no implicit lookup. */
        int rc=ubus_invoke(bus,p.e->id,"get_status",b.head,status_cb,&p,250);
        if(rc||p.invalid||p.count!=1||bytes+p.bytes>MAX_PAYLOAD){
            fprintf(stderr,"STATUS rc=%d invalid=%d data=%u\n",rc,p.invalid,p.count);
            blob_buf_free(&b);return 3;
        }
        bytes+=p.bytes;
        for(size_t j=0;j<i;j++)if(!strcmp(p.e->bssid,before.ap[j].bssid)){
            blob_buf_free(&b);return 3;
        }
    }
    blob_buf_free(&b);
    if(!scan(&after)||after.count!=before.count||bytes+after.bytes>MAX_PAYLOAD)return 4;
    bytes+=after.bytes;
    for(size_t i=0;i<before.count;i++){
        struct entry *a=&before.ap[i],*z=&after.ap[i];
        if(a->id!=z->id||a->type!=z->type||strcmp(a->path,z->path))return 4;
    }
    struct rusage u;assert(!getrusage(RUSAGE_SELF,&u));
    uint64_t cpu=(uint64_t)(u.ru_utime.tv_sec+u.ru_stime.tv_sec)*1000000+
        (uint64_t)u.ru_utime.tv_usec+(uint64_t)u.ru_stime.tv_usec;
    unsigned rss=hwm();
    uint64_t wall=micros()-start;
    if(cpu>100000||rss>16384||wall>1000000)return 5;
    for(size_t i=0;i<before.count;i++){
        struct entry *e=&before.ap[i];
        printf("AP %s %" PRIu32 " %" PRIu32 " %s %" PRIu32 " %s\n",e->path,e->id,e->type,e->bssid,e->freq,e->status);
    }
    printf("METRICS lookups=2 status=%zu calls=%zu payload_bytes=%zu cpu_us=%" PRIu64 " hwm_kib=%u wall_us=%" PRIu64 "\n",
        before.count,before.count+2,bytes,cpu,rss,wall);
    puts("WAIT_AUTHORITY");
    return 0;
}
int main(int argc,char **argv)
{
    uint64_t start=micros();
    assert(argc==3&&argv[1][0]=='/');
    assert(!uloop_init());
    bus=ubus_connect(argv[1]);assert(bus);
    ubus_add_uloop(bus);
    int rc=0;
    if(!strcmp(argv[2],"server"))server();
    else {assert(!strcmp(argv[2],"collect"));rc=collect(start);}
    ubus_free(bus);uloop_done();
    return rc;
}
