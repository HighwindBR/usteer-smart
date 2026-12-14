/* SPDX-License-Identifier: GPL-2.0-only */
#include "observer_lease_replay_fixture.h"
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
