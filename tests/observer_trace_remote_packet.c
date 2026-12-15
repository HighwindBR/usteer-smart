/* SPDX-License-Identifier: GPL-2.0-only */
/* Native synthetic datagram generator: stdout only, no sockets or RF. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../remote.h"

int main(int argc,char **argv)
{
    struct blob_buf b={};
    assert(argc==2 && (!strcmp(argv[1],"first") || !strcmp(argv[1],"second")));
    bool second=!strcmp(argv[1],"second");
    const uint8_t bssid[6]={2,0,0,0,1,second?0x42:0x41};
    const uint8_t mac[6]={2,0,0,0,0,second?0x42:0x41};
    assert(!blob_buf_init(&b,0));
    assert(blob_put_int32(&b,APMSG_ID,second?0x24681357:0x13572468));
    assert(blob_put_int32(&b,APMSG_SEQ,1));
    void *nodes=blob_nest_start(&b,APMSG_NODES);assert(nodes);
    void *node=blob_nest_start(&b,0);assert(node);
    assert(blob_put_string(&b,APMSG_NODE_NAME,second?"synthetic-remote-two":"synthetic-remote-one"));
    assert(blob_put_string(&b,APMSG_NODE_SSID,"synthetic"));
    assert(blob_put(&b,APMSG_NODE_BSSID,bssid,6));
    assert(blob_put_int32(&b,APMSG_NODE_FREQ,5180));
    assert(blob_put_int32(&b,APMSG_NODE_CHANNEL,36));
    assert(blob_put_int32(&b,APMSG_NODE_OP_CLASS,115));
    assert(blob_put_int32(&b,APMSG_NODE_N_ASSOC,1));
    assert(blob_put_int32(&b,APMSG_NODE_MAX_ASSOC,16));
    void *stations=blob_nest_start(&b,APMSG_NODE_STATIONS);assert(stations);
    void *row=blob_nest_start(&b,0);assert(row);
    assert(blob_put(&b,APMSG_STA_ADDR,mac,6));
    assert(blob_put_int32(&b,APMSG_STA_SIGNAL,(uint32_t)-57));
    assert(blob_put_int32(&b,APMSG_STA_TIMEOUT,30000));
    assert(blob_put_int32(&b,APMSG_STA_SEEN,0));
    assert(blob_put_int8(&b,APMSG_STA_CONNECTED,1));
    assert(blob_put_int8(&b,APMSG_STA_SEEN_5GHZ,1));
    assert(blob_put_int32(&b,APMSG_STA_LAST_CONNECTED,0));
    blob_nest_end(&b,row);blob_nest_end(&b,stations);
    blob_nest_end(&b,node);blob_nest_end(&b,nodes);
    size_t len=blob_pad_len(b.head);
    assert(fwrite(b.head,1,len,stdout)==len);
    assert(!fflush(stdout));
    blob_buf_free(&b);
    return 0;
}
