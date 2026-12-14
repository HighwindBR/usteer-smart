/* SPDX-License-Identifier: GPL-2.0-only */
#include "../observer/coordinator.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct obs_coordinator c,before;
static struct obs_census census;
static struct obs_inventory v;
static struct obs_publish p,old;
static struct obs_page page;
static struct obs_page_request q,cursor;
static struct obs_decision decision;

static void fresh(uint64_t now)
{
    census.generation=c.registry.generation;
    census.now_ms=census.topology_ms=now; ++census.topology_id;
    for(unsigned int i=0;i<census.ap_count;++i) {
        census.aps[i].captured_ms=now; ++census.aps[i].capture_id;
    }
}
static void setup(void)
{
    memset(&c,0,sizeof(c)); memset(&q,0,sizeof(q));
    assert(obs_coord_init(&c,71,0)==OBS_REG_OK);
    census=(struct obs_census){.session=71,.generation=1,.topology_complete=true,
        .ap_count=2,.client_count=2,
        .aps={{.ap={5,6,2462},.scope_id=12,.associated=2,.settled=true,.complete=true},
              {.ap={7,9,5745},.scope_id=12,.settled=true,.complete=true}},
        .clients={{.client=2,.entry_lifetime=3,.epoch=4,.receiver={5,6,2462}},
                  {.client=20,.entry_lifetime=30,.epoch=40,.receiver={5,6,2462}}}};
    fresh(1000);
    assert(obs_coord_commit(&c,&census)==OBS_REG_CHANGED && c.registry.generation==2);
    v=(struct obs_inventory){
        .current={.session=71,.client=2,.lifecycle=3,.epoch=4,
            .receiver={5,6,2462},.target={5,6,2462},
            .settled=true,.associated=true,.local_scope=true},
        .generation=2,.ttl_ms=5000,.scope_id=12,.comparison_domain=11,
        .complete=true,.count=1,
        .rows={{.ap={7,9,5745},.scope_id=12,.comparison_domain=11,
            .local=OBS_FACT_YES,.capable=OBS_FACT_YES,
            .capacity={.source=OBS_CAP_BOUND_REPLAY,.ap={7,9,5745},.generation=2,
                .scope_id=12,.ttl_ms=5000,.admission_limit=16,
                .busy_permille=200,.count_known=true,.busy_known=true}}}};
}
static void point(struct obs_ap target,uint64_t now,uint64_t id,uint16_t rcpi)
{
    struct obs_input x={.current=v.current,.observed=v.current,
        .source=OBS_DOWNLINK_BEACON,.now_ms=now,.collected_ms=now,
        .collection_ttl_ms=30000,.rf_ms=now,.rf_ttl_ms=30000,.rf_id=id,
        .present=true,.collection_time_present=true,.replay_verified=true,
        .rf_time_present=true,.rcpi=rcpi,.rsni=40,.rcpi_present=true,
        .rsni_present=true,.compatible_report=true};
    x.current.target=x.observed.target=target;
    assert(obs_coord_ingest(&c,v.generation,id,&x)==OBS_H_OK);
}
static void publish(uint64_t now)
{
    p=(struct obs_publish){.context_generation=c.registry.generation,.now_ms=now,
        .complete=true,.count=census.client_count};
    for(unsigned int i=0;i<p.count;++i)
        p.rows[i]=(struct obs_publish_row){
            .association_key=census.clients[i].entry_lifetime,
            .context_generation=p.context_generation,.evaluation_ms=now,.validity_ms=5000,
            .current_frequency=census.clients[i].receiver.frequency_mhz,
            .decision={.status=OBS_DEC_INSUFFICIENT,.reason=OBS_DEC_R_CONTEXT}};
    if(p.count && decision.candidate_id) {
        p.rows[0].decision=decision; p.rows[0].candidate_frequency=5745;
    }
    assert(obs_coord_publish(&c,&p)==OBS_SNAP_OK);
}
static void seeded(void)
{
    setup();
    for(uint64_t id=1;id<=5;++id) {
        uint64_t now=id*2000;
        fresh(now); assert(obs_coord_commit(&c,&census)==OBS_REG_OK);
        point(v.current.receiver,now,id,60);
        point(v.rows[0].ap,now,id,76);
        v.now_ms=v.captured_ms=v.rows[0].capacity.observed_ms=now;
        assert(obs_coord_evaluate(&c,&v,&decision)==OBS_REG_OK);
        publish(now);
    }
    assert(decision.status==OBS_DEC_WOULD_CONSIDER && c.history.used==2 &&
        c.decisions[0].pairs>=3 && c.snapshot.snapshot.ready);
    q.limit_present=true; q.limit=1;
    assert(obs_coord_read(&c,&q,10000,true,&page)==OBS_SNAP_OK && page.more);
    cursor=(struct obs_page_request){.cursor_present=true,.instance=page.instance,
        .generation=page.generation,.offset=page.next_offset};
    old=p;
}
static void erased(void)
{
    static const struct obs_decision_state zero[OBS_REG_CLIENT_MAX]={0};
    static const struct obs_history_slot empty[OBS_HISTORY_SLOTS]={0};
    assert(!c.history.used && !memcmp(c.history.slots,empty,sizeof(empty)) &&
        !memcmp(c.decisions,zero,sizeof(zero)) && !c.snapshot.snapshot.ready);
}
static void no_page(uint64_t now)
{
    static const struct obs_page zero={0};
    assert(obs_coord_read(&c,&q,now,true,&page)!=OBS_SNAP_OK);
    assert(!memcmp(&page,&zero,sizeof(page)));
}
static void changed(void)
{
    seeded(); before=c;
    assert(obs_coord_read(&c,&q,10001,true,&page)==OBS_SNAP_OK);
    assert(!memcmp(&c,&before,sizeof(c)));
    fresh(11000); census.clients[0].epoch++;
    assert(obs_coord_commit(&c,&census)==OBS_REG_CHANGED && c.registry.generation==3);
    erased(); no_page(11000);
    assert(obs_coord_read(&c,&cursor,11000,true,&page)==OBS_SNAP_RETRY);
    before=c;
    assert(obs_coord_publish(&c,&old)==OBS_SNAP_RETRY);
    assert(obs_coord_evaluate(&c,&v,&decision)==OBS_REG_RETRY);
    assert(!memcmp(&c,&before,sizeof(c)));
    /* New generation may publish a genuinely new evaluation, not old
     * rows re-labelled with a new generation. */
    old.context_generation=3; old.now_ms=11000;
    for(unsigned int i=0;i<old.count;++i) old.rows[i].context_generation=3;
    assert(obs_coord_publish(&c,&old)==OBS_SNAP_INVALID);
    erased(); no_page(11000);
    fresh(12000); assert(obs_coord_commit(&c,&census)==OBS_REG_CHANGED);
    decision=(struct obs_decision){0}; publish(12000);
    assert(obs_coord_read(&c,&q,12000,true,&page)==OBS_SNAP_OK);
    assert(obs_coord_read(&c,&cursor,12000,true,&page)==OBS_SNAP_RETRY);
}
static void invalidated(void)
{
    seeded();
    assert(obs_coord_invalidate(&c,71,2,11000)==OBS_REG_CHANGED);
    erased(); no_page(11000);
    assert(obs_coord_publish(&c,&old)==OBS_SNAP_RETRY);
    assert(obs_coord_commit(&c,&census)==OBS_REG_RETRY);
    fresh(12000); assert(obs_coord_commit(&c,&census)==OBS_REG_CHANGED);
    decision=(struct obs_decision){0}; publish(12000);
    assert(obs_coord_read(&c,&cursor,12000,true,&page)==OBS_SNAP_RETRY);
}
static void malformed(void)
{
    seeded(); fresh(11000); census.aps[0].associated=3;
    assert(obs_coord_commit(&c,&census)==OBS_REG_INVALID);
    erased(); no_page(11000);
    seeded(); fresh(11000); census.topology_complete=false;
    assert(obs_coord_commit(&c,&census)==OBS_REG_OVERFLOW);
    erased(); no_page(11000);
}
static void expired(void)
{
    seeded(); before=c;
    assert(obs_coord_read(&c,&q,15000,true,&page)==OBS_SNAP_EXPIRED);
    assert(!memcmp(&c,&before,sizeof(c)));
    assert(obs_coord_tick(&c,71,2,15000)==OBS_REG_EXPIRED);
    erased(); no_page(15000);
    fresh(16000); assert(obs_coord_commit(&c,&census)==OBS_REG_CHANGED);
    decision=(struct obs_decision){0}; publish(16000);
    assert(obs_coord_read(&c,&cursor,16000,true,&page)==OBS_SNAP_RETRY);
    setup(); fresh(2000); census.ap_count=census.client_count=0;
    assert(obs_coord_commit(&c,&census)==OBS_REG_CHANGED);
    decision=(struct obs_decision){0}; p=(struct obs_publish){.context_generation=c.registry.generation,
        .now_ms=6999,.complete=true};
    assert(obs_coord_publish(&c,&p)==OBS_SNAP_OK);
    assert(obs_coord_read(&c,&q,6999,true,&page)==OBS_SNAP_OK && !page.count && page.validity_ms==1);
    assert(obs_coord_tick(&c,71,c.registry.generation,7000)==OBS_REG_EXPIRED);
    erased(); no_page(7000);
}
static void terminals(void)
{
    seeded(); before=c;
    assert(obs_coord_tick(&c,71,1,1)==OBS_REG_RETRY);
    assert(!memcmp(&c,&before,sizeof(c)));
    assert(obs_coord_tick(&c,71,2,9999)==OBS_REG_CLOCK && c.stopped);
    erased(); no_page(11000);
    assert(obs_coord_init(&c,72,11000)==OBS_REG_INVALID);
    seeded(); c.registry.generation=UINT64_MAX; /* fixture exhaustion */
    assert(obs_coord_invalidate(&c,71,UINT64_MAX,11000)==OBS_REG_OVERFLOW && c.stopped);
    erased(); no_page(11000);
    seeded(); c.snapshot.generation=UINT64_MAX; /* fixture exhaustion */
    assert(obs_coord_invalidate(&c,71,2,11000)==OBS_REG_OVERFLOW && c.stopped);
    erased(); no_page(11000);
}
int main(void)
{
    changed(); puts("PASS coordinator changed census clears actual history/qualified decision/snapshot and fences stale writers/cursors");
    invalidated(); puts("PASS coordinator explicit invalidation synchronously erases dependents and admits fresh generation");
    malformed(); puts("PASS coordinator invalid/incomplete current census revokes all dependent evidence");
    expired(); puts("PASS coordinator expiry read is immutable; writer revokes populated and empty census at exact TTL");
    terminals(); puts("PASS coordinator stale clock writer isolated; current rollback and counter exhaustion terminally erase all stores");
    printf("PASS offline coordinator bytes=%zu\n",sizeof(c));
    return 0;
}
