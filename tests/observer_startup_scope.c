/* SPDX-License-Identifier: GPL-2.0-only */
#include "../observer/startup_scope.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static struct obs_scope_config cfg;
static struct obs_scope_mapping mapping;
static struct obs_discovery d;
static struct obs_startup_view view;
static struct obs_startup_scope startup;
static struct obs_req_pool requests;
static struct obs_completed_pool completed;
static void setup(bool known)
{
    memset(&cfg,0,sizeof(cfg)); memset(&mapping,0,sizeof(mapping)); memset(&d,0,sizeof(d));
    memset(&view,0,sizeof(view)); memset(&startup,0,sizeof(startup));
    memset(&requests,0,sizeof(requests)); memset(&completed,0,sizeof(completed));
    assert(obs_scope_parse(&cfg,"hostapd.b,hostapd.a"));
    assert(obs_discovery_begin(&d,71,3,100,true));
    assert(obs_discovery_note(&d,10) && obs_discovery_bind(&d,10,1));
    assert(obs_discovery_note(&d,11) && obs_discovery_bind(&d,11,2));
    assert(obs_discovery_finish(&d,71,3,110,true,2));
    struct obs_scope_seen seen[]={{"hostapd.a",1,10,true,true},{"hostapd.b",2,11,true,true}};
    assert(obs_scope_bind(&mapping,&cfg,&d,seen,2,71,3,4,110));
    view=(struct obs_startup_view){.session=71,.config=3,.gap=4,.revision=6,.count=2,
        .members={{.ap=2,.context=102,.peer=11,.frequency=known?5745:0,.enabled=true,.subscribed=true},
                  {.ap=1,.context=101,.peer=10,.frequency=known?2462:0,.enabled=true,.subscribed=true}}};
}
static void begin(void)
{
    assert(obs_startup_begin(&startup,&mapping,&d,&view,&requests,&completed,110));
}
static enum obs_startup_status check(uint64_t now)
{
    struct obs_startup_scope copy=startup;
    enum obs_startup_status rc=obs_startup_check(&startup,&d,&view,&requests,&completed,now);
    assert(!memcmp(&copy,&startup,sizeof(copy)));
    return rc;
}
static struct obs_req_binding binding(unsigned int i)
{
    const struct obs_startup_member *m=&view.members[i];
    return (struct obs_req_binding){.session=view.session,.ap=m->ap,.context=m->context,
        .config=view.config,.gap=view.gap,.peer=m->peer,.seq=1};
}
static void open_request(unsigned int i,uint64_t now)
{
    obs_completed_drop(&completed,view.members[i].ap);
    assert(obs_req_open(&requests,binding(i),now));
}
static void finish(unsigned int i,uint64_t captured,uint64_t client)
{
    struct obs_req_binding b=binding(i);
    uint64_t ticket=obs_req_data(&requests,b,captured);
    struct obs_req_stage req;
    struct obs_life_entry row={.id=client+100,.ap=b.ap,.client=client,.epoch=client+200};
    assert(ticket && obs_req_stage_rows(&requests,b,ticket,view.revision,&row.id,1));
    assert(obs_req_take(&requests,b,captured+1,view.revision,true,&req));
    struct obs_completed_fence f={view.session,b.ap,b.context,view.config,view.gap,
        view.revision,b.peer,view.members[i].frequency};
    assert(obs_completed_record(&completed,&req,f,captured+1,&row));
}
static void capture(unsigned int i,uint64_t now,uint64_t client)
{
    open_request(i,now-1); finish(i,now,client);
}
static void context(unsigned int i,int frequency,uint64_t now)
{
    ++view.gap; ++view.revision;
    uint64_t high=0;
    for(unsigned int j=0;j<view.count;++j)
        if(view.members[j].context>high) high=view.members[j].context;
    view.members[i].context=high+1;
    view.members[i].frequency=frequency;
    assert(obs_startup_transition(&startup,OBS_STARTUP_CONTEXT,view.members[i].ap,
        &d,&view,&requests,&completed,now));
}
int main(void)
{
    setup(false); begin();
    assert(check(110)==OBS_STARTUP_WAIT_CONTEXT);
    context(0,5745,120);
    /* The original mapping is irrevocably blocked, not rebound. */
    obs_scope_revoke(&mapping);
    assert(!obs_scope_current(&mapping,&d,71,3,view.gap,120));
    assert(check(120)==OBS_STARTUP_WAIT_CONTEXT);
    capture(0,130,10);
    context(1,2462,140);
    assert(check(140)==OBS_STARTUP_WAIT_CAPTURE);
    capture(1,150,20);
    assert(check(151)==OBS_STARTUP_WAIT_CAPTURE); /* old AP capture fenced */
    capture(0,160,10);
    assert(check(161)==OBS_STARTUP_CANDIDATE && mapping.blocked && !mapping.bound);
    assert(startup.original_gap==4 && startup.discovery_ms==100 && startup.discovery_completed_ms==110 &&
        d.captured_ms==100 && d.completed_ms==110 && d.serial==1);
    assert(!obs_startup_begin(&startup,&mapping,&d,&view,&requests,&completed,162));
    puts("PASS startup diagnostic learns both contexts without rebinding original mapping or refreshing discovery");
    open_request(0,170);
    assert(check(170)==OBS_STARTUP_WAIT_CAPTURE);
    finish(0,171,10);
    assert(check(172)==OBS_STARTUP_CANDIDATE);
    assert(obs_startup_revoke(&startup,71) && check(172)==OBS_STARTUP_BLOCKED);
    assert(!obs_startup_begin(&startup,&mapping,&d,&view,&requests,&completed,173));
    puts("PASS startup pending removes candidate and terminal unknown loss prevents reuse");

    setup(true); begin(); open_request(0,120);
    ++view.revision;
    assert(obs_startup_transition(&startup,OBS_STARTUP_REVISION,0,&d,&view,&requests,&completed,121));
    finish(0,130,10); capture(1,140,20);
    assert(check(141)==OBS_STARTUP_WAIT_CAPTURE); /* request issued before floor */
    capture(0,150,10);
    assert(check(151)==OBS_STARTUP_CANDIDATE);
    puts("PASS startup rejects post-boundary DATA from pre-boundary request ticket");
    capture(0,4800,10); capture(1,4802,20);
    assert(check(5099)==OBS_STARTUP_CANDIDATE);
    assert(check(5100)==OBS_STARTUP_EXPIRED);
    ++view.revision;
    assert(!obs_startup_transition(&startup,OBS_STARTUP_REVISION,0,&d,&view,&requests,&completed,5100));
    assert(check(5100)==OBS_STARTUP_BLOCKED);
    puts("PASS startup original discovery expiry remains exact despite fresh captures");

    setup(true); begin(); capture(0,200,10); capture(1,1200,20);
    assert(check(1201)==OBS_STARTUP_CANDIDATE);
    capture(1,1202,20); assert(check(1203)==OBS_STARTUP_WAIT_CAPTURE);
    capture(0,1204,20); assert(check(1205)==OBS_STARTUP_INVALID);
    capture(0,1206,10); assert(check(1207)==OBS_STARTUP_CANDIDATE);
    struct obs_startup_scope before=startup;
    ++view.session; ++view.revision;
    assert(check(1207)==OBS_STARTUP_INVALID);
    assert(!obs_startup_transition(&startup,OBS_STARTUP_REVISION,0,&d,&view,&requests,&completed,1207));
    assert(!obs_startup_revoke(&startup,72) && !memcmp(&before,&startup,sizeof(before)));
    --view.session; --view.revision;
    puts("PASS startup strict skew duplicate association and stale session rejection");
    for(unsigned int i=0;i<12;++i) {
        setup(false); begin(); ++view.gap; ++view.revision;
        view.members[0].context+=10; view.members[0].frequency=5745;
        uint64_t now=120;
        switch(i) {
        case 0: ++view.gap; break;
        case 1: ++view.revision; break;
        case 2: ++view.members[1].context; break;
        case 3: ++view.members[0].peer; break;
        case 4: view.members[1].enabled=false; break;
        case 5: view.members[1].subscribed=false; break;
        case 6: ++view.config; break;
        case 7: obs_discovery_invalidate(&d); break;
        case 8: now=109; break;
        case 9: view.members[0].frequency=1; break;
        case 10: view.members[0].context=view.members[1].context; break;
        case 11: view.members[0].context=101; view.members[1].context=120; break;
        }
        assert(!obs_startup_transition(&startup,OBS_STARTUP_CONTEXT,2,&d,&view,&requests,&completed,now));
        assert(startup.blocked && !startup.started);
    }
    puts("PASS startup ambiguous gap revision peer membership config invalid discovery clock and frequency fail terminally");
    setup(true); begin(); capture(0,200,10); capture(1,202,20);
    assert(check(203)==OBS_STARTUP_CANDIDATE);
    ++d.completed_ms; assert(check(203)==OBS_STARTUP_INVALID); --d.completed_ms;
    ++view.members[0].context; assert(check(203)==OBS_STARTUP_INVALID); --view.members[0].context;
    requests.blocked=true; assert(check(203)==OBS_STARTUP_INVALID);
    requests.blocked=false; completed.serial=UINT64_MAX; assert(check(203)==OBS_STARTUP_INVALID);
    puts("PASS startup source mutation and exhausted producer cannot retain candidate");
    setup(false); obs_scope_revoke(&mapping);
    assert(!obs_startup_begin(&startup,&mapping,&d,&view,&requests,&completed,110) && startup.blocked);
    setup(false); --view.count;
    assert(!obs_startup_begin(&startup,&mapping,&d,&view,&requests,&completed,110) && startup.blocked);
    puts("PASS startup cannot begin from blocked mapping or incomplete membership");
    printf("PASS startup scope bytes=%zu\n",sizeof(startup));
    return 0;
}
