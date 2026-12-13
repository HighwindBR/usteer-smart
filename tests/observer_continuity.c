/* SPDX-License-Identifier: GPL-2.0-only */
#include "../observer/continuity.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static struct obs_continuity state;
static struct obs_continuity_authority a;
static struct obs_discovery d;
static struct obs_closed_scope c;
static struct obs_completed_pool p;
static struct obs_continuity_record out;
static void setup(void)
{
    memset(&state,0,sizeof(state)); memset(&a,0,sizeof(a)); memset(&d,0,sizeof(d));
    memset(&c,0,sizeof(c)); memset(&p,0,sizeof(p));
    a.session=71; a.config=3; a.gap=4; a.scope_token=42;
    a.count=2; a.verified=a.event_continuity=true;
    c.session=71; c.config=3; c.gap=4; c.revision=6;
    c.count=2; c.authoritative=c.continuous=true; c.topology_id=1; c.topology_ms=100;
    assert(obs_discovery_begin(&d,71,3,100,true));
    for(unsigned int i=0;i<2;++i) {
        a.members[i]=(struct obs_continuity_member){.ap=i+1,.peer=i+10,.scope_id=42};
        c.members[i]=(struct obs_scope_member){.fence={71,i+1,i+100,3,4,6,i+10,2462},.scope_id=42};
        assert(obs_discovery_note(&d,i+10)); assert(obs_discovery_bind(&d,i+10,i+1));
    }
    assert(obs_discovery_finish(&d,71,3,110,true,2));
}
static void bind_scope(void) { assert(obs_continuity_bind(&state,&a,&d,110)); }
static enum obs_continuity_status record(unsigned int i,uint64_t time)
{
    struct obs_completed_fence f=c.members[i].fence;
    struct obs_req_stage req={.binding={.session=f.session,.ap=f.ap,.context=f.context,
        .config=f.config,.gap=f.gap,.peer=f.peer,.seq=1},.ticket=p.serial+1,
        .issued_ms=time-1,.captured_ms=time,.revision=f.revision,.seen=true,.staged=true};
    assert(obs_completed_record(&p,&req,f,time+1,NULL));
    return obs_continuity_observe(&state,&d,&p,&c,42,p.serial,time+1);
}
static bool read_at(uint64_t now) { return obs_continuity_read(&state,&d,&p,&c,42,now,&out); }
static void first(void) {bind_scope(); assert(record(0,200)==OBS_CONT_WAIT); assert(record(1,300)==OBS_CONT_OK);}
int main(void)
{
    setup(); first();
    assert(read_at(301) && out.lease_id==1 && out.discovery_ms==100 && out.validated_ms==200);
    assert(record(0,4000)==OBS_CONT_WAIT);
    assert(!read_at(4001) && !out.lease_id);
    assert(record(1,4100)==OBS_CONT_OK);
    assert(read_at(5200) && out.lease_id==2 && out.validated_ms==4000 && out.discovery_ms==100);
    assert(!obs_discovery_read(&d,71,3,5200,&(struct obs_discovery){0}));
    struct obs_leased_census batch;
    struct obs_census strict;
    assert(obs_assemble(&d,&p,&c,1,5200,&strict)==OBS_ASSEMBLY_STALE);
    assert(obs_assemble_leased(&state,&d,&p,&c,42,1,5200,&batch)==OBS_ASSEMBLY_OK);
    assert(batch.census.topology_ms==100 && batch.census.topology_id==1 &&
        batch.proof.discovery_ms==100 && batch.proof.lease_id==2 &&
        batch.proof.validated_ms==4000 && batch.census.aps[0].captured_ms==4000);
    struct obs_registry reg={0};
    assert(obs_registry_init(&reg,71,100)==OBS_REG_OK);
    assert(obs_registry_commit(&reg,&batch.census)==OBS_REG_INVALID);
    assert(!reg.ready); /* old Registry contract still enforced */
    puts("PASS leased envelope preserves discovery provenance; strict Registry refuses expired original topology");
    assert(record(0,8000)==OBS_CONT_WAIT);
    assert(record(1,8100)==OBS_CONT_OK);
    assert(read_at(12999) && out.lease_id==3 && out.validated_ms==8000);
    assert(!read_at(13000));
    assert(obs_assemble_leased(&state,&d,&p,&c,42,1,13000,&batch)==OBS_ASSEMBLY_STALE);
    assert(!batch.census.topology_id && !batch.proof.lease_id);
    assert(record(0,13000)==OBS_CONT_EXPIRED && state.blocked);
    puts("PASS continuity three real-style rounds beyond original discovery TTL, oldest receipt expiry and terminal gap");
    setup(); first();
    struct obs_continuity saved=state;
    assert(obs_continuity_observe(&state,&d,&p,&c,42,p.serial,301)==OBS_CONT_REPLAY);
    assert(!memcmp(&saved,&state,sizeof(state)));
    assert(read_at(400) && read_at(500) && !memcmp(&saved,&state,sizeof(state)));
    assert(obs_continuity_observe(&state,&d,&p,&c,42,p.serial,501)==OBS_CONT_WAIT);
    assert(state.active.lease_id==1 && state.active.validated_ms==200);
    /* A failed pool record can advance last_ms without minting a token.
     * It must not turn the old terminal into a new successful event. */
    setup(); bind_scope(); assert(record(0,200)==OBS_CONT_WAIT);
    struct obs_completed_fence f=c.members[1].fence;
    struct obs_req_stage req={.binding={.session=f.session,.ap=f.ap,.context=f.context,
        .config=f.config,.gap=f.gap,.peer=f.peer,.seq=1},.ticket=2,.issued_ms=299,
        .captured_ms=300,.revision=f.revision,.seen=true,.staged=true};
    assert(obs_completed_record(&p,&req,f,301,NULL)); /* no observe yet */
    struct obs_completed_fence unrelated=f; unrelated.ap=99; unrelated.peer=99;
    assert(!obs_completed_record(&p,&req,unrelated,302,NULL));
    assert(p.last_ms==302 && p.serial==2);
    assert(obs_continuity_observe(&state,&d,&p,&c,42,2,302)==OBS_CONT_WAIT && !state.ready);
    puts("PASS continuity replay, failed terminal and read cannot mint token or advance source time");
    setup(); a.verified=false; assert(!obs_continuity_bind(&state,&a,&d,110) && state.blocked);
    setup(); a.event_continuity=false; assert(!obs_continuity_bind(&state,&a,&d,110));
    setup(); a.count=1; assert(!obs_continuity_bind(&state,&a,&d,110));
    setup(); a.members[1]=a.members[0]; assert(!obs_continuity_bind(&state,&a,&d,110));
    setup(); a.count=0; assert(!obs_continuity_bind(&state,&a,&d,110));
    setup(); first(); c.members[1].fence.peer=99;
    assert(!read_at(301));
    assert(obs_continuity_observe(&state,&d,&p,&c,42,p.serial,301)==OBS_CONT_SCOPE && state.blocked);
    puts("PASS continuity independent nonempty authority, exact membership and replacement fail closed");
    setup(); first(); obs_discovery_invalidate(&d); assert(!read_at(301));
    assert(obs_continuity_observe(&state,&d,&p,&c,42,p.serial,301)==OBS_CONT_SCOPE);
    assert(!obs_continuity_bind(&state,&a,&d,301));
    setup(); first(); ++c.config; assert(!read_at(301));
    assert(obs_continuity_observe(&state,&d,&p,&c,42,p.serial,301)==OBS_CONT_SCOPE);
    setup(); first(); ++c.gap; assert(!read_at(301));
    assert(obs_continuity_observe(&state,&d,&p,&c,42,p.serial,301)==OBS_CONT_SCOPE);
    setup(); first(); obs_continuity_revoke(&state); assert(!read_at(301));
    puts("PASS continuity event/config/gap/transport revocation terminal");
    setup(); first(); ++c.revision;
    ++c.members[0].fence.revision; ++c.members[1].fence.revision;
    assert(!read_at(301)); assert(record(0,400)==OBS_CONT_WAIT);
    assert(record(1,500)==OBS_CONT_OK && read_at(501) && out.revision==7);
    setup(); first();
    assert(obs_continuity_observe(&state,&d,&p,&c,42,p.serial,300)==OBS_CONT_CLOCK);
    setup(); first(); state.serial=UINT64_MAX;
    assert(record(0,400)==OBS_CONT_REPLAY); assert(record(1,500)==OBS_CONT_BLOCKED);
    printf("PASS continuity revision renewal, clock rollback and exhaustion; bytes=%zu\n",sizeof(state));
    return 0;
}
