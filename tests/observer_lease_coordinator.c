/* SPDX-License-Identifier: GPL-2.0-only */
#include "../observer/lease_coordinator.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static struct obs_continuity s;
static struct obs_continuity_authority a;
static struct obs_discovery d;
static struct obs_closed_scope c;
static struct obs_completed_pool p;
static struct obs_lease_coordinator owner,saved;
#define g (owner.gate)
static const struct obs_lease_sources src={&s,&d,&p,&c};
static void setup(void)
{
    memset(&s,0,sizeof(s)); memset(&a,0,sizeof(a)); memset(&d,0,sizeof(d));
    memset(&c,0,sizeof(c)); memset(&p,0,sizeof(p)); memset(&owner,0,sizeof(owner));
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
    assert(obs_lease_coord_init(&owner,&s,&d,110)==OBS_REG_OK);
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
static struct obs_lease_writer writer(void)
{
    return (struct obs_lease_writer){71,g.generation,g.evaluation_generation};
}
static enum obs_reg_status commit(uint64_t now)
{
    return obs_lease_coord_commit(&owner,writer(),now,&src);
}
static enum obs_reg_status direct(uint64_t now)
{
    return obs_lease_coord_commit_synthetic_uninterrupted(&owner,writer(),now,&src);
}
static enum obs_reg_status tick(uint64_t now)
{
    return obs_lease_coord_tick(&owner,writer(),now,&src);
}
static void first(void)
{
    setup(); record(0,200); record(1,300);
    assert(commit(301)==OBS_REG_CHANGED && g.generation==2);
}
static struct obs_page_request cursor;
static void fixture_cursor(uint64_t now)
{
    struct obs_page page;
    struct obs_page_request q={.limit_present=true,.limit=1};
    assert(obs_lease_coord_read(&owner,writer(),&q,now,&src,true,&page)==OBS_SNAP_OK && page.more);
    cursor=(struct obs_page_request){.cursor_present=true,.instance=page.instance,
        .generation=page.generation,.offset=page.next_offset};
}
static struct obs_decision evaluate_with_capacity_ttl(uint64_t now,uint64_t rf_id,uint64_t cap_ttl)
{
    struct obs_decision result={0};
    for(unsigned int i=0;i<2;++i) {
        struct obs_registered_context ctx;
        assert(obs_lease_gate_evaluation_lookup(&g,71,g.generation,g.evaluation_generation,
            300u+i,now,&src,&ctx)==OBS_REG_OK);
        struct obs_ap target=g.active.census.aps[1u-i].ap;
        struct obs_inventory inv={.current=ctx.context,.generation=ctx.generation,
            .now_ms=now,.captured_ms=now,.ttl_ms=5000,.scope_id=ctx.scope_id,
            .comparison_domain=11,.complete=true,.count=1,
            .rows={{.ap=target,.scope_id=ctx.scope_id,.comparison_domain=11,
                .local=OBS_FACT_YES,.capable=OBS_FACT_YES,
                .capacity={.source=OBS_CAP_BOUND_REPLAY,.ap=target,.generation=ctx.generation,
                    .scope_id=ctx.scope_id,.observed_ms=now,.ttl_ms=cap_ttl,
                    .admission_limit=16,.busy_permille=200,.count_known=true,.busy_known=true}}}};
        if(!i) {
            struct obs_input x={.observed=ctx.context,.current=ctx.context,
                .source=OBS_DOWNLINK_BEACON,.now_ms=now,.collected_ms=now,
                .collection_ttl_ms=30000,.rf_ms=now,.rf_ttl_ms=30000,.rf_id=rf_id,
                .present=true,.collection_time_present=true,.replay_verified=true,
                .rf_time_present=true,.rcpi=60,.rsni=40,.rcpi_present=true,.rsni_present=true,
                .compatible_report=true};
            assert(now>=g.evaluation_floor_ms);
            assert(obs_lease_coord_ingest(&owner,writer(),rf_id,&x,&src)==OBS_H_OK);
            x.current.target=x.observed.target=target; x.rcpi=76;
            assert(obs_lease_coord_ingest(&owner,writer(),rf_id,&x,&src)==OBS_H_OK);
        }
        struct obs_decision dec;
        assert(obs_lease_coord_evaluate(&owner,writer(),&inv,&src,&dec)==OBS_REG_OK);
        if(!i) result=dec;
    }
    assert(obs_lease_coord_publish(&owner,writer(),now,&src)==OBS_SNAP_OK);
    return result;
}
static struct obs_decision fixture_evaluate(uint64_t now,uint64_t rf_id)
{
    return evaluate_with_capacity_ttl(now,rf_id,5000);
}
static void cleared(void)
{
    assert(!owner.core.history.used && !owner.core.snapshot.snapshot.ready);
    for(unsigned int i=0;i<OBS_REG_CLIENT_MAX;++i)
        assert(!owner.core.decisions[i].bound && !owner.core.evaluated[i].association_key &&
            !owner.core.evaluated_horizon[i].validity_ms);
}
static void pipeline(bool synthetic)
{
    first();
    struct obs_decision dec={0};
    for(uint64_t id=1;id<=7;++id) {
        uint64_t now=id*1000;
        if(id==5 || id==7) {
            fixture_cursor(now-1000);
            struct obs_lease_writer stale=writer();
            uint64_t renew=id==5?4201:6501;
            record(0,renew-101); record(1,renew-1);
            assert((synthetic?direct(renew):commit(renew))==OBS_REG_CHANGED);
            if(synthetic) assert(owner.core.history.used==2 && g.evaluation_generation==2);
            else cleared();
            struct obs_page page;
            assert(obs_lease_coord_read(&owner,writer(),&cursor,renew,&src,true,&page)==OBS_SNAP_RETRY);
            assert(obs_lease_coord_publish(&owner,writer(),renew,&src)==OBS_SNAP_UNAVAILABLE);
            saved=owner;
            assert(obs_lease_coord_tick(&owner,stale,1,&src)==OBS_REG_RETRY);
            stale=writer(); --stale.evaluation;
            assert(obs_lease_coord_tick(&owner,stale,1,&src)==OBS_REG_RETRY);
            assert(!memcmp(&owner,&saved,sizeof(owner)));
        }
        dec=fixture_evaluate(now,id);
        if(id<7 || !synthetic) assert(dec.status!=OBS_DEC_WOULD_CONSIDER);
    }
    if(synthetic) assert(dec.status==OBS_DEC_WOULD_CONSIDER && dec.sustained_ms==4000);
    fixture_cursor(7000);
    obs_completed_drop(&p,c.members[0].fence.ap);
    struct obs_page page;
    saved=owner;
    assert(obs_lease_coord_read(&owner,writer(),&cursor,7100,&src,true,&page)==OBS_SNAP_UNAVAILABLE);
    assert(!memcmp(&owner,&saved,sizeof(owner)));
    assert(tick(7100)==OBS_REG_UNAVAILABLE);
    cleared();
    record(0,7200); record(1,7300);
    assert(direct(7301)==OBS_REG_CHANGED);
    assert(obs_lease_coord_read(&owner,writer(),&cursor,7301,&src,true,&page)==OBS_SNAP_RETRY);
    dec=fixture_evaluate(7400,8);
    assert(dec.status==OBS_DEC_OBSERVE && !dec.pairs);
}
static void terminal(void)
{
    first(); (void)fixture_evaluate(1000,1);
    assert(obs_lease_coord_stop(&owner,writer(),1001)==OBS_REG_UNAVAILABLE);
    assert(g.stopped && owner.core.stopped && !g.ready); cleared();
    assert(commit(1002)==OBS_REG_UNAVAILABLE);
    assert(obs_lease_coord_init(&owner,&s,&d,1002)==OBS_REG_INVALID);
    first(); (void)fixture_evaluate(1000,1);
    assert(tick(999)==OBS_REG_CLOCK && owner.core.stopped && g.stopped); cleared();
    first(); (void)fixture_evaluate(1000,1);
    owner.core.snapshot.generation=UINT64_MAX;
    assert(obs_lease_coord_invalidate(&owner,writer(),1001)==OBS_REG_OVERFLOW);
    assert(g.stopped && owner.core.stopped && !g.ready); cleared();
}
static void expiry(void)
{
    first(); (void)fixture_evaluate(1000,1);
    assert(tick(5200)==OBS_REG_EXPIRED); cleared();
    assert(!g.ready && !g.stopped);
}
/* A direct proof renewal must not extend a separate capacity/RF horizon.
 * Use real shared coordinator state, not a fixture-written decision. */
static void horizon(void)
{
    first();
    struct obs_decision dec={0};
    for(uint64_t id=1;id<=7;++id) {
        if(id==5) { record(0,4100); record(1,4200); assert(direct(4201)==OBS_REG_CHANGED); }
        if(id==7) { record(0,6400); record(1,6500); assert(direct(6501)==OBS_REG_CHANGED); }
        dec=fixture_evaluate(id*1000,id);
    }
    assert(dec.status==OBS_DEC_WOULD_CONSIDER);
    dec=evaluate_with_capacity_ttl(7100,8,100);
    assert(dec.status==OBS_DEC_WOULD_CONSIDER && owner.core.evaluated_horizon[0].validity_ms==100);
    record(0,7150); record(1,7250);
    assert(direct(7251)==OBS_REG_CHANGED && g.evaluation_generation==2);
    assert(owner.core.evaluated_horizon[0].at_ms==7100 &&
        owner.core.evaluated_horizon[0].validity_ms==100 && !owner.core.snapshot.snapshot.ready);
    dec=fixture_evaluate(7300,9);
    assert(dec.status==OBS_DEC_OBSERVE && dec.pairs==1 && !owner.core.decisions[0].qualified);
}
static void every_writer_and_reader(void)
{
    first(); (void)fixture_evaluate(1000,1);
    const struct obs_page_request q={0};
    static const struct obs_page empty={0};
    struct obs_page page;
    struct obs_input in={.current={.session=71},.now_ms=1};
    struct obs_inventory inv={.current={.session=71},.generation=g.evaluation_generation,.now_ms=1};
    struct obs_decision dec;
    saved=owner;
    /* Same proof/generation, exact source and exact time is an idempotent
     * commit: it must not discard the existing valid publication. */
    assert(commit(1000)==OBS_REG_OK);
    assert(!memcmp(&owner,&saved,sizeof(owner)));
    struct obs_lease_writer stale=writer(); --stale.proof;
    for(unsigned int i=0;i<2;++i) {
        if(i) { stale=writer(); --stale.evaluation; inv.generation=stale.evaluation; }
        assert(obs_lease_coord_commit(&owner,stale,1,NULL)==OBS_REG_RETRY);
        assert(obs_lease_coord_commit_synthetic_uninterrupted(&owner,stale,1,NULL)==OBS_REG_RETRY);
        assert(obs_lease_coord_tick(&owner,stale,1,NULL)==OBS_REG_RETRY);
        assert(obs_lease_coord_invalidate(&owner,stale,1)==OBS_REG_RETRY);
        assert(obs_lease_coord_stop(&owner,stale,1)==OBS_REG_RETRY);
        assert(obs_lease_coord_ingest(&owner,stale,1,&in,NULL)==OBS_H_GENERATION);
        assert(obs_lease_coord_evaluate(&owner,stale,&inv,NULL,&dec)==OBS_REG_RETRY &&
            dec.status==OBS_DEC_INSUFFICIENT);
        assert(obs_lease_coord_publish(&owner,stale,1,NULL)==OBS_SNAP_RETRY);
        assert(obs_lease_coord_read(&owner,stale,&q,1,NULL,true,&page)==OBS_SNAP_RETRY &&
            !memcmp(&page,&empty,sizeof(page)));
        assert(!memcmp(&owner,&saved,sizeof(owner)));
    }
    assert(obs_lease_coord_read(&owner,writer(),&q,1,NULL,false,&page)==OBS_SNAP_DENIED &&
        !memcmp(&page,&empty,sizeof(page)));
    assert(!memcmp(&owner,&saved,sizeof(owner)));
    /* Each actual write must check current sources even if the caller
     * omits an explicit preliminary tick. Simulated observed loss. */
    for(unsigned int i=0;i<3;++i) {
        first(); (void)fixture_evaluate(1000,1);
        struct obs_lease_writer w=writer();
        in.now_ms=1001; inv.now_ms=1001; inv.generation=w.evaluation;
        obs_completed_drop(&p,c.members[0].fence.ap);
        if(i==0) assert(obs_lease_coord_ingest(&owner,w,2,&in,&src)==OBS_H_GENERATION);
        if(i==1) assert(obs_lease_coord_evaluate(&owner,w,&inv,&src,&dec)==OBS_REG_UNAVAILABLE &&
            dec.status==OBS_DEC_INSUFFICIENT);
        if(i==2) assert(obs_lease_coord_publish(&owner,w,1001,&src)==OBS_SNAP_UNAVAILABLE);
        assert(g.generation==w.proof+1 && g.evaluation_generation==w.evaluation+1);
        cleared();
    }
}
int main(void)
{
    pipeline(true); puts("PASS lease coordinator synthetic direct renewal qualifies actual shared evaluation and fences stale generations and cursor");
    pipeline(false); puts("PASS lease coordinator conservative renewal and observed gap erase evaluation and require fresh publication");
    terminal(); puts("PASS lease coordinator terminal stop clock and snapshot exhaustion synchronously erase both stores");
    expiry(); puts("PASS lease coordinator exact proof expiry revokes dependents");
    horizon(); puts("PASS lease coordinator renewal never extends independent capacity horizon or qualified dwell");
    every_writer_and_reader(); puts("PASS lease coordinator all writer operations reject stale proof/evaluation before clock or source mutation; lost source revokes");
    printf("PASS offline lease coordinator bytes=%zu\n",sizeof(owner));
    return 0;
}
