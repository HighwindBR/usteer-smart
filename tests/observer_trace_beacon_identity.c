/* SPDX-License-Identifier: GPL-2.0-only */
/* Test-only node handler, linked into disposable executables, never installed.
 * No RF or live node identity: the two exact synthetic names only. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "usteer.h"
#include "node.h"

static void beacon_fixture_node(struct usteer_node *node)
{
    const char *name=usteer_node_name(node);
    uint8_t id[6]={2,0,0,0,1,0};
    assert(node->type==NODE_TYPE_LOCAL);
    if (!strcmp(name,"hostapd.synthetic-a"))
        id[5]=1;
    else if (!strcmp(name,"hostapd.synthetic-b"))
        id[5]=2;
    else
        abort();
    usteer_telemetry_context_changed(node);
    memcpy(node->bssid,id,sizeof(id));
    fprintf(stderr,"BEACON FIXTURE identity %s %u\n",name,id[5]);
}
static struct usteer_node_handler beacon_fixture_handler={
    .init_node=beacon_fixture_node,
};
static void __usteer_init beacon_fixture_init(void)
{
    const char *socket=getenv("OBSERVER_TRACE_SOCKET");
    const char *flag=getenv("OBSERVER_BEACON_FIXTURE");
    assert(socket && socket[0]=='/' && flag && !strcmp(flag,"1"));
    list_add(&beacon_fixture_handler.list,&node_handlers);
}
