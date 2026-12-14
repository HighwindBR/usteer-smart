/* SPDX-License-Identifier: GPL-2.0-only */
#include "../observer/lease_gate.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static struct obs_continuity s;
static struct obs_continuity_authority a;
static struct obs_discovery d;
static struct obs_closed_scope c;
static struct obs_completed_pool p;
static struct obs_lease_gate g,saved;
static struct obs_leased_census out;
static uint64_t ttl;
static const struct obs_lease_sources src={&s,&d,&p,&c};
static void setup(void)
{
    memset(&s,0,sizeof(s)); memset(&a,0,sizeof(a)); memset(&d,0,sizeof(d));
    memset(&c,0,sizeof(c)); memset(&p,0,sizeof(p)); memset(&g,0,sizeof(g));
    a=(struct obs_continuity_authority){.session=71,.config=3,.gap=4,.scope_token=42,
        .count=2,.verified=true,.event_continuity=true};
    c=(struct obs_closed_scope){.session=71,.config=3,.gap=4,.revision=6,
        .count=2,.authoritative=true,.continuous=true,.topology_id=1,.topology_ms=100};
    assert(obs_discovery_begin(&d,71,3,100,true));
    for(unsigned int i=0;i<2;++i) {
        a.members[i]=(struct obs_continuity_member){.ap=i+1,.peer=i+10,.scope_id=42};
        c.members[i]=(struct obs_scope_member){.fence={71,i+1,i+100,3,4,6,i+10,2462},.scope_id=42};
        assert(obs_discovery_note(&d,i+10) && obs_discovery_bind(&d,i+10,i+1));
    }
    assert(obs_discovery_finish(&d,71,3,110,true,2));
    assert(obs_continuity_bind(&s,&a,&d,110));
    assert(obs_lease_gate_init(&g,&s,&d,110)==OBS_REG_OK);
}
static void record(unsigned int i,uint64_t now)
{
    struct obs_completed_fence f=c.members[i].fence;
    struct obs_life_entry row={.id=200u+i,.client=300u+i,.epoch=400u+i,.ap=f.ap};
    struct obs_req_stage req={.binding={.session=f.session,.ap=f.ap,.context=f.context,
        .config=f.config,.gap=f.gap,.peer=f.peer,.seq=1},.ticket=p.serial+1,
        .issued_ms=now-1,.captured_ms=now,.revision=f.revision,.seen=true,.staged=true,
        .count=1,.ids={row.id}};
    assert(obs_completed_record(&p,&req,f,now+1,&row));
    enum obs_continuity_status rc=obs_continuity_observe(&s,&d,&p,&c,42,p.serial,now+1);
    assert(rc==OBS_CONT_WAIT || rc==OBS_CONT_REPLAY || rc==OBS_CONT_OK);
}
static enum obs_reg_status commit(uint64_t now) {return obs_lease_gate_commit(&g,71,g.generation,now,&src);}
static enum obs_reg_status tick(uint64_t now) {return obs_lease_gate_tick(&g,71,g.generation,now,&src);}
static enum obs_reg_status read_at(uint64_t now) {return obs_lease_gate_read(&g,71,g.generation,now,&src,&out,&ttl);}
static void first(void)
{
    setup(); record(0,200); record(1,300);
    assert(commit(301)==OBS_REG_CHANGED && g.generation==2);
}
static void unavailable(void)
{
    static const struct obs_leased_census zero={0};
    assert(!g.ready && !memcmp(&g.active,&zero,sizeof(zero)));
}
static void renewal(void)
{
    first(); saved=g;
    assert(read_at(400)==OBS_REG_OK && ttl==4800 && out.census.client_count==2 &&
        out.census.topology_ms==100 && out.census.now_ms==301 &&
        out.proof.validated_ms==200 && out.proof.lease_id==1);
    assert(!memcmp(&g,&saved,sizeof(g)));
    assert(commit(401)==OBS_REG_OK && g.generation==2 && g.active.census.now_ms==301);
    record(0,4000); record(1,4100);
    assert(read_at(4101)==OBS_REG_RETRY && !ttl && !out.proof.lease_id);
    assert(commit(4101)==OBS_REG_CHANGED && g.generation==3);
    assert(read_at(5200)==OBS_REG_OK && ttl==3800 && out.census.topology_ms==100 &&
        out.proof.discovery_ms==100 && out.proof.validated_ms==4000 && out.proof.lease_id==2);
    struct obs_registry strict={0};
    assert(obs_registry_init(&strict,71,100)==OBS_REG_OK);
    struct obs_census raw=out.census;
    raw.generation=1; raw.now_ms=5200;
    assert(obs_registry_commit(&strict,&raw)==OBS_REG_INVALID && !strict.ready);
    record(0,8000); record(1,8100);
    assert(commit(8101)==OBS_REG_CHANGED && g.generation==4);
    saved=g;
    assert(read_at(12999)==OBS_REG_OK && ttl==1);
    assert(read_at(13000)==OBS_REG_EXPIRED && !ttl && !out.proof.lease_id);
    assert(!memcmp(&g,&saved,sizeof(g)));
    assert(tick(13000)==OBS_REG_EXPIRED && g.generation==5);
    unavailable();
}
static void pending(void)
{
    first(); struct obs_completed_pool before=p;
    obs_completed_drop(&p,c.members[0].fence.ap);
    saved=g;
    assert(read_at(1000)==OBS_REG_UNAVAILABLE && !memcmp(&g,&saved,sizeof(g)));
    assert(tick(1000)==OBS_REG_UNAVAILABLE && g.generation==3);
    unavailable(); assert(g.high.lease_id==1);
    p=before; /* adversarial fixture restores old exact source, no new proof */
    assert(commit(1001)==OBS_REG_RETRY && g.generation==3);
    unavailable();
    record(0,1100); record(1,1200);
    assert(commit(1201)==OBS_REG_CHANGED && g.generation==4 && g.high.lease_id==2);
    assert(read_at(1201)==OBS_REG_OK && out.proof.validated_ms==1100);
    saved=g;
    assert(obs_lease_gate_commit(&g,71,2,1,&src)==OBS_REG_RETRY);
    assert(obs_lease_gate_tick(&g,72,4,1,&src)==OBS_REG_RETRY);
    assert(!memcmp(&g,&saved,sizeof(g)));
}
static void contradiction(void)
{
    first();
    p.slots[0].rows[0].epoch++; /* same proof/token, different row */
    assert(read_at(301)==OBS_REG_INVALID);
    assert(tick(301)==OBS_REG_INVALID && g.stopped);
    unavailable();
    first(); ++c.gap;
    assert(commit(301)==OBS_REG_INVALID && g.stopped); unavailable();
    first(); obs_continuity_revoke(&s);
    assert(tick(301)==OBS_REG_INVALID && g.stopped); unavailable();
    first(); c.members[0].fence.peer++;
    assert(commit(301)==OBS_REG_INVALID && g.stopped); unavailable();
}
static void terminal(void)
{
    first(); saved=g;
    assert(obs_lease_gate_tick(&g,71,1,1,&src)==OBS_REG_RETRY);
    assert(!memcmp(&g,&saved,sizeof(g)));
    assert(tick(300)==OBS_REG_CLOCK && g.stopped); unavailable();
    first(); g.generation=UINT64_MAX; /* fixture exhaustion */
    assert(obs_lease_gate_invalidate(&g,71,UINT64_MAX,301)==OBS_REG_OVERFLOW && g.stopped);
    unavailable();
    first(); assert(obs_lease_gate_stop(&g,71,2,301)==OBS_REG_UNAVAILABLE && g.stopped);
    unavailable(); assert(commit(302)==OBS_REG_UNAVAILABLE);
    assert(obs_lease_gate_init(&g,&s,&d,302)==OBS_REG_INVALID);
}
static void lookup(void)
{
    first();
    struct obs_registered_context x;
    saved=g;
    assert(obs_lease_gate_lookup(&g,71,2,300,500,&src,&x)==OBS_REG_OK &&
        x.context.client==300 && x.context.lifecycle==200 && x.context.epoch==400 &&
        x.context.receiver.id==1 && x.context.receiver.generation==100 &&
        x.context.local_scope && x.generation==2 && x.scope_id==42 && x.validity_ms==4700);
    assert(!memcmp(&g,&saved,sizeof(g)));
    assert(obs_lease_gate_lookup(&g,71,2,999,500,&src,&x)==OBS_REG_NOT_FOUND && !x.context.client);
    assert(obs_lease_gate_lookup(&g,71,1,300,500,&src,&x)==OBS_REG_RETRY && !x.context.client);
    assert(obs_lease_gate_lookup(&g,71,2,300,500,NULL,&x)==OBS_REG_UNAVAILABLE && !x.context.client);
    assert(obs_lease_gate_tick(&g,71,2,500,NULL)==OBS_REG_UNAVAILABLE && g.generation==3);
    unavailable();
    assert(commit(501)==OBS_REG_RETRY);
    record(0,600); record(1,700);
    assert(commit(701)==OBS_REG_CHANGED && g.generation==4);
    assert(obs_lease_gate_lookup(&g,71,4,300,701,&src,&x)==OBS_REG_OK && x.generation==4);
    obs_completed_clear(&p);
    assert(tick(701)==OBS_REG_INVALID && g.stopped); unavailable();
}
static void malformed_proof(void)
{
    setup(); record(0,200); record(1,300);
    s.active.session++;
    assert(commit(301)==OBS_REG_INVALID && g.stopped); unavailable();
    setup(); record(0,200); record(1,300);
    s.active.lease_id++;
    assert(commit(301)==OBS_REG_INVALID && g.stopped); unavailable();
    setup(); record(0,200); record(1,300);
    s.active.validated_ms++;
    assert(commit(301)==OBS_REG_INVALID && g.stopped); unavailable();
    setup(); record(0,200); record(1,300);
    s.active.completed_ms--;
    assert(commit(301)==OBS_REG_INVALID && g.stopped); unavailable();
    first(); record(0,400); record(1,500);
    p.slots[0].rows[0].epoch--; /* source regression under a new proof */
    assert(commit(501)==OBS_REG_INVALID && g.stopped); unavailable();
}
static void boundary_floor(void)
{
    first();
    record(0,1000);
    assert(tick(1001)==OBS_REG_UNAVAILABLE && g.generation==3);
    record(1,1100);
    assert(commit(1101)==OBS_REG_RETRY && !g.ready && g.high.lease_id==1);
    /* First capture predates the revocation boundary. A fully new round
     * after the boundary is required, even though lease 2 was valid. */
    record(0,1200); record(1,1300);
    assert(commit(1301)==OBS_REG_CHANGED && g.high.lease_id==3 &&
        g.generation==4 && g.active.proof.validated_ms==1200);
    assert(read_at(1301)==OBS_REG_OK && ttl==4899);
}
static enum obs_reg_status direct(uint64_t now)
{
    return obs_lease_gate_commit_synthetic_uninterrupted(&g,71,g.generation,now,&src);
}
static void separate_generations(void)
{
    first();
    assert(g.generation==2 && g.evaluation_generation==2 && g.evaluation_floor_ms==301);
    record(0,4000); record(1,4100);
    assert(direct(4101)==OBS_REG_CHANGED && g.generation==3 &&
        g.evaluation_generation==2 && g.evaluation_floor_ms==301);
    struct obs_registered_context x;
    assert(obs_lease_gate_evaluation_lookup(&g,71,3,2,300,4101,&src,&x)==OBS_REG_OK &&
        x.generation==2 && x.validity_ms==4899);
    assert(obs_lease_gate_evaluation_lookup(&g,71,2,2,300,4101,&src,&x)==OBS_REG_RETRY && !x.context.client);
    assert(obs_lease_gate_evaluation_lookup(&g,71,3,1,300,4101,&src,&x)==OBS_REG_RETRY && !x.context.client);
    saved=g;
    assert(obs_lease_gate_commit_synthetic_uninterrupted(&g,71,2,1,&src)==OBS_REG_RETRY &&
        !memcmp(&g,&saved,sizeof(g)));
    /* Observed unavailable interval always revokes both domains. */
    obs_completed_drop(&p,c.members[0].fence.ap);
    assert(tick(4200)==OBS_REG_UNAVAILABLE && g.generation==4 &&
        g.evaluation_generation==3 && g.evaluation_floor_ms==4200);
    record(0,4300); record(1,4400);
    assert(direct(4401)==OBS_REG_CHANGED && g.generation==5 &&
        g.evaluation_generation==4 && g.evaluation_floor_ms==4401);
    /* Default commit never preserves evaluation, even on stable context. */
    record(0,4500); record(1,4600);
    assert(commit(4601)==OBS_REG_CHANGED && g.generation==6 && g.evaluation_generation==5);
}
static void direct_negative(void)
{
    first(); record(0,4000); record(1,4100);
    assert(direct(5200)==OBS_REG_CHANGED && g.evaluation_generation==3); /* old exact expiry */
    first(); record(0,1000); record(1,1100);
    record(0,2000); record(1,2100);
    assert(direct(2101)==OBS_REG_CHANGED && g.high.lease_id==3 &&
        g.evaluation_generation==3); /* skipped proof */
    first(); ++c.revision;
    for(unsigned int i=0;i<c.count;++i) c.members[i].fence.revision=c.revision;
    record(0,400); record(1,500);
    assert(direct(501)==OBS_REG_CHANGED && g.evaluation_generation==3);
    first(); record(0,400); record(1,500);
    p.slots[0].rows[0].epoch++;
    assert(direct(501)==OBS_REG_CHANGED && g.evaluation_generation==3);
    first(); g.evaluation_generation=UINT64_MAX;
    assert(obs_lease_gate_invalidate(&g,71,2,301)==OBS_REG_OVERFLOW && g.stopped);
    unavailable();
}
int main(void)
{
    renewal(); puts("PASS lease gate revalidates original proof beyond discovery TTL without weakening strict Registry or renewing reads");
    pending(); puts("PASS lease gate pending boundary fences old lease and stale writers; new captures recover in new generation");
    contradiction(); puts("PASS lease gate same-token row contradiction, peer gap and authority revocation terminally fail closed");
    terminal(); puts("PASS lease gate clock rollback exhaustion and explicit stop erase active rows without reuse");
    lookup(); puts("PASS lease gate context lookup revalidates proof; missing source and terminal pool loss revoke");
    malformed_proof(); puts("PASS lease gate independently cross-checks proof identity timestamps and forward association lifetime");
    boundary_floor(); puts("PASS lease gate revocation floor refuses a valid lease spanning the observed unavailable boundary");
    separate_generations(); puts("PASS synthetic direct proof renewal separates evaluation generation, observed pending resets both");
    direct_negative(); puts("PASS direct renewal resets on old expiry skipped proof revision or membership change; exhaustion stops");
    printf("PASS offline lease gate bytes=%zu\n",sizeof(g));
    return 0;
}
