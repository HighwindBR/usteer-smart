/* SPDX-License-Identifier: GPL-2.0-only */
/* Pinned libubus only, private broker. No usteer/hostapd or real RF. */
#include <assert.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <libubus.h>
#include <libubox/blobmsg.h>

static struct ubus_request_data held;
static bool pending;
static int serve(struct ubus_context *ctx,struct ubus_object *obj,
    struct ubus_request_data *req,const char *method,struct blob_attr *msg)
{
    (void)obj; (void)msg;
    if(!strcmp(method,"hold")) {
        assert(!pending);
        ubus_defer_request(ctx,req,&held);
        pending=true;
        return 0;
    }
    assert(pending);
    assert(!strcmp(method,"release_ok") || !strcmp(method,"release_error"));
    bool ok=!strcmp(method,"release_ok");
    if(ok) {
        struct blob_buf b={};
        assert(!blob_buf_init(&b,0));
        assert(!blobmsg_add_u32(&b,"cookie",UINT32_C(123456)));
        assert(!ubus_send_reply(ctx,&held,b.head));
        blob_buf_free(&b);
    }
    pending=false;
    ubus_complete_deferred_request(ctx,&held,ok?0:UBUS_STATUS_UNKNOWN_ERROR);
    memset(&held,0,sizeof(held));
    puts(ok?"SERVER RELEASE DATA STATUS OK":"SERVER RELEASE STATUS ERROR");
    fflush(stdout);
    return 0;
}
static const struct ubus_method methods[]={
    UBUS_METHOD_NOARG("hold",serve),
    UBUS_METHOD_NOARG("release_ok",serve),
    UBUS_METHOD_NOARG("release_error",serve),
};
static struct ubus_object_type type=UBUS_OBJECT_TYPE("reentry.fixture",methods);
static struct ubus_object object={.name="reentry.fixture",.type=&type,
    .methods=methods,.n_methods=ARRAY_SIZE(methods)};
static void server(struct ubus_context *ctx)
{
    assert(!ubus_add_object(ctx,&object));
    puts("READY");fflush(stdout);
    uloop_run();
}

struct trial {
    struct ubus_request held_req,gate_req;
    bool synchronous,ok,inside_sync,gate_done;
    uintptr_t anchor,data_distance,status_distance;
    int data_depth,status_depth;
    unsigned data_count,status_count;
};
static uintptr_t displacement(uintptr_t a,uintptr_t b)
{
    return a>b?a-b:b-a;
}
static void data(struct ubus_request *req,int type_id,struct blob_attr *msg)
{
    (void)type_id;
    struct trial *t=req->priv;
    assert(req==&t->held_req && t->ok && !t->data_count && !t->status_count);
    assert(t->inside_sync==t->synchronous && !t->gate_done);
    assert(req->ctx->stack_depth==(t->synchronous?1:0));
    const struct blobmsg_policy policy={.name="cookie",.type=BLOBMSG_TYPE_INT32};
    struct blob_attr *tb=NULL;
    assert(msg && !blobmsg_parse(&policy,1,&tb,blob_data(msg),blob_len(msg)));
    assert(tb && blobmsg_get_u32(tb)==UINT32_C(123456));
    t->data_depth=req->ctx->stack_depth;
    t->data_distance=displacement(t->anchor,(uintptr_t)__builtin_frame_address(0));
    ++t->data_count;
}
static void complete(struct ubus_request *req,int ret)
{
    struct trial *t=req->priv;
    assert(req==&t->held_req && !t->status_count && !t->gate_done);
    assert(t->inside_sync==t->synchronous);
    assert(req->ctx->stack_depth==(t->synchronous?1:0));
    assert(ret==(t->ok?0:UBUS_STATUS_UNKNOWN_ERROR));
    assert(t->data_count==(unsigned)t->ok);
    t->status_depth=req->ctx->stack_depth;
    t->status_distance=displacement(t->anchor,(uintptr_t)__builtin_frame_address(0));
    ++t->status_count;
}
static void gate_complete(struct ubus_request *req,int ret)
{
    struct trial *t=req->priv;
    assert(req==&t->gate_req && !t->synchronous && !t->inside_sync && !t->gate_done);
    assert(!ret && t->status_count==1 && !req->ctx->stack_depth);
    t->gate_done=true;
    uloop_end();
}
static bool deadline_expired;
static void deadline_cb(struct uloop_timeout *timer)
{
    (void)timer;
    deadline_expired=true;
    uloop_end();
}
static void client(struct ubus_context *ctx,const char *mode)
{
    struct trial t={.data_depth=-1,.status_depth=-1};
    t.synchronous=!strncmp(mode,"sync-",5);
    t.ok=!strcmp(mode,"sync-ok") || !strcmp(mode,"async-ok");
    assert(t.ok || !strcmp(mode,"sync-error") || !strcmp(mode,"async-error"));
    assert(t.synchronous || !strncmp(mode,"async-",6));
    uint32_t id=0;
    assert(!ubus_lookup_id(ctx,"reentry.fixture",&id) && id);
    assert(!ctx->stack_depth && list_empty(&ctx->requests));
    struct blob_buf b={};
    assert(!blob_buf_init(&b,0));
    /* FIFO on the same client connection: server must hold first request
     * before releasing it from the second request's handler. */
    assert(!ubus_invoke_async(ctx,id,"hold",b.head,&t.held_req));
    t.held_req.priv=&t;
    t.held_req.data_cb=data;
    t.held_req.complete_cb=complete;
    ubus_complete_request_async(ctx,&t.held_req);
    const char *method=t.ok?"release_ok":"release_error";
    t.anchor=(uintptr_t)__builtin_frame_address(0);
    if(t.synchronous) {
        t.inside_sync=true;
        assert(!ubus_invoke(ctx,id,method,b.head,NULL,NULL,3000));
        t.inside_sync=false;
        assert(t.status_count==1);
        t.gate_done=true;
    } else {
        assert(!ubus_invoke_async(ctx,id,method,b.head,&t.gate_req));
        t.gate_req.priv=&t;
        t.gate_req.complete_cb=gate_complete;
        ubus_complete_request_async(ctx,&t.gate_req);
        /* Pinned uloop_run_timeout(nonnegative) processes only one
         * event-loop iteration, not a full wait until completion. */
        struct uloop_timeout deadline={.cb=deadline_cb};
        assert(!uloop_timeout_set(&deadline,3000));
        uloop_run();
        uloop_timeout_cancel(&deadline);
        assert(!deadline_expired);
    }
    if(!t.gate_done || t.status_count!=1 || t.data_count!=(unsigned)t.ok)
        fprintf(stderr,"incomplete mode=%s gate=%d data=%u status=%u depth=%d\n",
            mode,(int)t.gate_done,t.data_count,t.status_count,ctx->stack_depth);
    assert(t.gate_done && t.status_count==1 && t.data_count==(unsigned)t.ok);
    assert(!ctx->stack_depth && list_empty(&ctx->requests) && list_empty(&ctx->pending));
    assert(list_empty(&t.held_req.pending) && t.held_req.status_msg);
    blob_buf_free(&b);
    printf("PASS REENTRY %s data_count=%u status_count=%u data_depth=%d status_depth=%d data_frame_delta=%" PRIuPTR " status_frame_delta=%" PRIuPTR "\n",
        mode,t.data_count,t.status_count,t.data_depth,t.status_depth,t.data_distance,t.status_distance);
}
int main(int argc,char **argv)
{
    assert(argc==3 && argv[1][0]=='/');
    assert(!uloop_init());
    struct ubus_context *ctx=ubus_connect(argv[1]);
    assert(ctx);
    ubus_add_uloop(ctx);
    if(!strcmp(argv[2],"server")) server(ctx);
    else client(ctx,argv[2]);
    ubus_free(ctx);
    uloop_done();
    return 0;
}
