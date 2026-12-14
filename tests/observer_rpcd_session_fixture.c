/* SPDX-License-Identifier: GPL-2.0-only */
/* Exact upstream rpcd session.c, isolated harness, no other rpcd plugins,
 * UCI apply, persistence or host configuration. */
#include <libubus.h>
#include <rpcd/session.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
char apply_sid[RPC_SID_LEN+1]; /* no pending UCI apply in this fixture */
int main(int argc,char **argv)
{
    assert(argc==2);
    setvbuf(stdout,NULL,_IONBF,0);
    assert(!uloop_init());
    struct ubus_context *ctx=ubus_connect(argv[1]);
    assert(ctx);
    ubus_add_uloop(ctx);
    assert(!rpc_session_api_init(ctx));
    puts("SESSION_READY");
    uloop_run();
    ubus_free(ctx); uloop_done();
    return 0;
}
