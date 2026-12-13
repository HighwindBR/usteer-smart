/* SPDX-License-Identifier: GPL-2.0-only */
#include "../observer/completed.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static struct obs_completed_fence f = {71,1,2,3,4,6,10,2462};
static struct obs_req_stage s = {
    .binding={.session=71,.ap=1,.context=2,.config=3,.gap=4,.peer=10,.seq=5},
    .ticket=1,.issued_ms=100,.captured_ms=200,.revision=5,
    .ids={8},.count=1,.seen=true,.staged=true
};
static struct obs_life_entry row = {.id=8,.ap=1,.client=9,.epoch=11};
int main(void)
{
    struct obs_completed_pool p = {0};
    struct obs_completed_ap out;
    assert(obs_completed_record(&p,&s,f,300,&row));
    assert(obs_completed_read(&p,f,5199,&out));
    assert(out.capture_id==1 && out.request_ticket==1 && out.captured_ms==200 &&
        out.completed_ms==300 && out.rows[0].epoch==11);
    assert(!obs_completed_read(&p,f,5200,&out) && !out.capture_id);
    assert(!obs_completed_record(&p,&s,f,400,&row)); /* stale replay */
    assert(obs_completed_read(&p,f,400,&out) && out.capture_id==1);
    struct obs_completed_fence wrong=f; ++wrong.revision;
    assert(!obs_completed_read(&p,wrong,400,&out));
    obs_completed_drop(&p,1);
    assert(!obs_completed_read(&p,f,400,&out));
    assert(!obs_completed_record(&p,&s,f,400,&row));
    s.ticket=2; s.issued_ms=400; s.captured_ms=410;
    assert(obs_completed_record(&p,&s,f,420,&row));
    assert(obs_completed_read(&p,f,420,&out) && out.capture_id==2);
    puts("PASS completed AP original DATA time, separate token, replay/pending/revision/expiry fences");
    s.ticket=3; s.count=33;
    assert(!obs_completed_record(&p,&s,f,430,&row));
    assert(!obs_completed_read(&p,f,430,&out));
    s.ticket=4; s.count=1; row.epoch=0;
    assert(!obs_completed_record(&p,&s,f,440,&row));
    s.ticket=5; s.count=0;
    assert(obs_completed_record(&p,&s,f,450,NULL));
    assert(obs_completed_read(&p,f,450,&out) && !out.count && out.capture_id==3);
    obs_completed_forget(&p,1);
    assert(!obs_completed_read(&p,f,450,&out));
    puts("PASS completed AP overflow/missing epoch fail closed, valid empty and removal");
    memset(&p,0,sizeof(p));
    s.count=0;
    for (unsigned int i=0;i<OBS_LIFE_AP_MAX;++i) {
        s.ticket=i+1; s.binding.ap=f.ap=i+1;
        assert(obs_completed_record(&p,&s,f,500+i,NULL));
    }
    s.ticket=17; s.binding.ap=f.ap=17;
    assert(!obs_completed_record(&p,&s,f,520,NULL));
    obs_completed_forget(&p,1);
    assert(obs_completed_record(&p,&s,f,520,NULL));
    s.ticket=18;
    assert(!obs_completed_record(&p,&s,f,519,NULL));
    assert(p.blocked && !obs_completed_read(&p,f,520,&out));
    memset(&p,0,sizeof(p)); p.serial=UINT64_MAX;
    assert(!obs_completed_record(&p,&s,f,520,NULL) && p.blocked);
    obs_completed_clear(&p);
    assert(!obs_completed_record(&p,&s,f,520,NULL));
    printf("PASS completed AP capacity, clock rollback, token exhaustion and terminal clear; bytes=%zu\n",sizeof(p));
    return 0;
}
