/* SPDX-License-Identifier: GPL-2.0-only */
#include "../observer/request.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct obs_req_binding binding(uint64_t ap)
{
    return (struct obs_req_binding){ .session=1, .ap=ap, .context=2,
        .config=3, .gap=4, .peer=5, .seq=6 };
}
int main(void)
{
    struct obs_req_pool p = {};
    struct obs_req_stage out;
    struct obs_req_binding b = binding(10);
    uint64_t ids[2] = {20,21};
    assert(obs_req_open(&p,b,100));
    uint64_t t = obs_req_data(&p,b,110);
    assert(t && obs_req_stage_rows(&p,b,t,7,ids,2));
    assert(obs_req_take(&p,b,120,7,true,&out));
    assert(out.ticket==t && out.issued_ms==100 && out.captured_ms==110 &&
           out.count==2 && out.ids[0]==20 && out.ids[1]==21);
    assert(!obs_req_take(&p,b,120,7,true,&out) && !out.ticket);
    assert(obs_req_open(&p,b,121));
    uint64_t t2=obs_req_data(&p,b,122);
    assert(t2>t && !obs_req_stage_rows(&p,b,t,7,ids,2));
    assert(obs_req_stage_rows(&p,b,t2,7,ids,2));
    assert(!obs_req_take(&p,b,123,8,true,&out) && !out.ticket);
    puts("PASS request original receipt time, consume-once, stale ticket and revision fence");

    assert(obs_req_open(&p,b,200));
    t=obs_req_data(&p,b,201);
    assert(t && obs_req_stage_rows(&p,b,t,9,ids,2));
    assert(!obs_req_take(&p,b,5200,9,true,&out)); /* exact expiry */
    assert(obs_req_open(&p,b,5201));
    assert(!obs_req_data(&p,b,10201)); /* DATA at expiry */
    assert(!obs_req_take(&p,b,10201,9,true,&out));
    assert(obs_req_open(&p,b,10202));
    t=obs_req_data(&p,b,10203);
    assert(t && obs_req_stage_rows(&p,b,t,9,NULL,0));
    struct obs_req_binding changed=b;
    changed.config++;
    assert(!obs_req_take(&p,changed,10204,9,true,&out));
    assert(obs_req_open(&p,b,10205));
    assert(obs_req_data(&p,b,10206));
    assert(!obs_req_data(&p,b,10207));
    assert(!obs_req_take(&p,b,10208,9,true,&out));
    assert(obs_req_open(&p,b,10209));
    assert(!obs_req_data(&p,b,10208) && p.blocked);
    assert(!obs_req_take(&p,b,10210,9,true,&out));
    assert(!obs_req_open(&p,b,10211));
    puts("PASS request expiry, changed config, duplicate DATA and backward clock fail closed");

    memset(&p,0,sizeof(p));
    for(unsigned int i=0;i<OBS_LIFE_AP_MAX;i++)
        assert(obs_req_open(&p,binding(i+1),1));
    assert(!obs_req_open(&p,binding(17),1));
    assert(obs_req_cancel(&p,1) && obs_req_open(&p,binding(17),2));
    b=binding(17);
    t=obs_req_data(&p,b,2);
    assert(t);
    ids[1]=ids[0];
    assert(!obs_req_stage_rows(&p,b,t,9,ids,2));
    assert(!obs_req_take(&p,b,3,9,true,&out));
    obs_req_clear(&p);
    assert(!obs_req_cancel(&p,2));
    p.serial=UINT64_MAX;
    assert(!obs_req_open(&p,b,4) && p.blocked);
    printf("PASS request bounded 16 slots, duplicate row, clear and no wrap; bytes=%zu\n",sizeof(p));
    memset(&p,0,sizeof(p));
    assert(obs_req_open(&p,b,10));
    assert(obs_req_data(&p,b,11));
    obs_req_stop(&p);
    assert(p.blocked && !obs_req_cancel(&p,b.ap));
    assert(!obs_req_open(&p,b,12) && !obs_req_data(&p,b,12));
    assert(!obs_req_take(&p,b,12,9,true,&out) && !out.ticket);
    obs_req_clear(&p);
    assert(p.blocked && !obs_req_open(&p,b,13));
    puts("PASS terminal request stop clears pending and cannot be reopened");
    return 0;
}
