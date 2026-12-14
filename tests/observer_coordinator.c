/* SPDX-License-Identifier: GPL-2.0-only */
#include "../observer/coordinator.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct obs_coordinator c,before;
static struct obs_census census;
static struct obs_inventory v;
static uint64_t old_generation,old_now;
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
    for(unsigned int i=0;i<census.client_count;++i) {
        struct obs_inventory inv=v;
        const struct obs_census_client *cl=&census.clients[i];
        inv.current=(struct obs_context){.session=71,.client=cl->client,
            .lifecycle=cl->entry_lifetime,.epoch=cl->epoch,.receiver=cl->receiver,
            .target=cl->receiver,.settled=true,.associated=true,.local_scope=true};
        inv.generation=c.registry.generation;
        inv.now_ms=inv.captured_ms=inv.rows[0].capacity.observed_ms=now;
        inv.rows[0].capacity.generation=inv.generation;
        struct obs_decision actual;
        assert(obs_coord_evaluate(&c,&inv,&actual)==OBS_REG_OK);
        if(!i) decision=actual;
    }
    assert(obs_coord_publish(&c,71,c.registry.generation,now)==OBS_SNAP_OK);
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
        publish(now);
    }
    assert(decision.status==OBS_DEC_WOULD_CONSIDER && c.core.history.used==2 &&
        c.core.decisions[0].pairs>=3 && c.core.snapshot.snapshot.ready);
    q.limit_present=true; q.limit=1;
    assert(obs_coord_read(&c,&q,10000,true,&page)==OBS_SNAP_OK && page.more);
    cursor=(struct obs_page_request){.cursor_present=true,.instance=page.instance,
        .generation=page.generation,.offset=page.next_offset};
    old_generation=c.registry.generation; old_now=10000;
}
static void erased(void)
{
    static const struct obs_decision_state zero[OBS_REG_CLIENT_MAX]={0};
    static const struct obs_history_slot empty[OBS_HISTORY_SLOTS]={0};
    static const struct obs_publish_row rows[OBS_REG_CLIENT_MAX]={0};
    assert(!c.core.history.used && !memcmp(c.core.history.slots,empty,sizeof(empty)) &&
        !memcmp(c.core.decisions,zero,sizeof(zero)) &&
        !memcmp(c.core.evaluated,rows,sizeof(rows)) && !c.core.snapshot.snapshot.ready);
    for(unsigned int i=0;i<OBS_REG_CLIENT_MAX;++i)
        assert(!c.core.evaluated_horizon[i].at_ms && !c.core.evaluated_horizon[i].validity_ms);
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
    assert(obs_coord_read(&c,&q,10000,true,&page)==OBS_SNAP_OK);
    assert(!memcmp(&c,&before,sizeof(c)));
    fresh(11000); census.clients[0].epoch++;
    assert(obs_coord_commit(&c,&census)==OBS_REG_CHANGED && c.registry.generation==3);
    erased(); no_page(11000);
    assert(obs_coord_read(&c,&cursor,11000,true,&page)==OBS_SNAP_RETRY);
    before=c;
    assert(obs_coord_publish(&c,71,old_generation,old_now)==OBS_SNAP_RETRY);
    assert(obs_coord_evaluate(&c,&v,&decision)==OBS_REG_RETRY);
    assert(!memcmp(&c,&before,sizeof(c)));
    assert(obs_coord_publish(&c,71,3,11000)==OBS_SNAP_UNAVAILABLE);
    struct obs_inventory stale=v; stale.generation=3; stale.now_ms=11000;
    assert(obs_coord_evaluate(&c,&stale,&decision)==OBS_REG_INVALID);
    erased(); no_page(11000);
    publish(11000);
    assert(obs_coord_read(&c,&q,11000,true,&page)==OBS_SNAP_OK);
    assert(obs_coord_read(&c,&cursor,11000,true,&page)==OBS_SNAP_RETRY);
}
static void invalidated(void)
{
    seeded();
    assert(obs_coord_invalidate(&c,71,2,11000)==OBS_REG_CHANGED);
    erased(); no_page(11000);
    assert(obs_coord_publish(&c,71,old_generation,old_now)==OBS_SNAP_RETRY);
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
    assert(obs_coord_publish(&c,71,c.registry.generation,6999)==OBS_SNAP_OK);
    assert(obs_coord_read(&c,&q,6999,true,&page)==OBS_SNAP_OK && !page.count && page.validity_ms==1);
    assert(obs_coord_tick(&c,71,c.registry.generation,7000)==OBS_REG_EXPIRED);
    erased(); no_page(7000);
}
static void terminals(void)
{
    seeded(); before=c;
    assert(obs_coord_tick(&c,71,1,1)==OBS_REG_RETRY);
    assert(!memcmp(&c,&before,sizeof(c)));
    assert(obs_coord_tick(&c,71,2,9999)==OBS_REG_CLOCK && c.core.stopped);
    erased(); no_page(11000);
    assert(obs_coord_init(&c,72,11000)==OBS_REG_INVALID);
    seeded(); c.registry.generation=UINT64_MAX; /* fixture exhaustion */
    assert(obs_coord_invalidate(&c,71,UINT64_MAX,11000)==OBS_REG_OVERFLOW && c.core.stopped);
    erased(); no_page(11000);
    seeded(); c.core.snapshot.generation=UINT64_MAX; /* fixture exhaustion */
    assert(obs_coord_invalidate(&c,71,2,11000)==OBS_REG_OVERFLOW && c.core.stopped);
    erased(); no_page(11000);
}
static void evaluated_only(void)
{
    seeded(); before=c;
    assert(obs_coord_publish(&c,71,2,10000)==OBS_SNAP_RETRY);
    assert(!memcmp(&c,&before,sizeof(c)));
    assert(obs_coord_publish(&c,71,2,10001)==OBS_SNAP_UNAVAILABLE);
    assert(obs_coord_read(&c,&q,10001,true,&page)==OBS_SNAP_OK);
    fresh(11000); assert(obs_coord_commit(&c,&census)==OBS_REG_OK);
    point(v.current.receiver,11000,6,60);
    no_page(11000);
    assert(obs_coord_publish(&c,71,2,11000)==OBS_SNAP_UNAVAILABLE);
    publish(11000);
    assert(obs_coord_read(&c,&q,11000,true,&page)==OBS_SNAP_OK);
    struct obs_input bad={.current=v.current,.collected_ms=11000,.now_ms=11000,
        .collection_time_present=true};
    bad.current.epoch++;
    assert(obs_coord_ingest(&c,2,7,&bad)==OBS_H_INVALID);
    erased(); no_page(11000);
}
static void horizon(void)
{
    seeded();
    assert(c.core.snapshot.snapshot.validity_ms==5000);
    before=c;
    assert(obs_coord_read(&c,&q,14999,true,&page)==OBS_SNAP_OK);
    assert(!memcmp(&c,&before,sizeof(c)));
    assert(obs_coord_read(&c,&q,15000,true,&page)==OBS_SNAP_EXPIRED);
    /* Capacity is required even when it excludes the candidate. */
    seeded();
    struct obs_inventory inv=v;
    inv.now_ms=inv.captured_ms=10001;
    inv.rows[0].capacity.observed_ms=10000;
    inv.rows[0].capacity.ttl_ms=701;
    inv.rows[0].capacity.busy_permille=900;
    assert(obs_coord_evaluate(&c,&inv,&decision)==OBS_REG_OK &&
        decision.status==OBS_DEC_NO_CANDIDATE && c.core.evaluated[0].validity_ms==700);
    no_page(10001);
    inv.current.client=20; inv.current.lifecycle=30; inv.current.epoch=40;
    assert(obs_coord_evaluate(&c,&inv,&decision)==OBS_REG_OK);
    assert(obs_coord_publish(&c,71,2,10001)==OBS_SNAP_OK);
    assert(obs_coord_read(&c,&q,10700,true,&page)==OBS_SNAP_OK && page.validity_ms==700);
    assert(obs_coord_read(&c,&q,10701,true,&page)==OBS_SNAP_EXPIRED);
    /* A non-oldest point can expire first; retain the original point TTL,
     * not only the age of the newest or oldest point. */
    seeded();
    struct obs_input x={.observed=v.current,.current=v.current,.source=OBS_DOWNLINK_BEACON,
        .now_ms=10100,.collected_ms=10100,.collection_ttl_ms=5000,
        .rf_ms=10100,.rf_ttl_ms=800,.rf_id=6,.present=true,.collection_time_present=true,
        .replay_verified=true,.rf_time_present=true,.rcpi=60,.rsni=40,
        .rcpi_present=true,.rsni_present=true,.compatible_report=true};
    assert(obs_coord_ingest(&c,2,6,&x)==OBS_H_OK);
    x.current.target=x.observed.target=v.rows[0].ap; x.rcpi=76; x.rf_ttl_ms=2000;
    assert(obs_coord_ingest(&c,2,6,&x)==OBS_H_OK);
    point(v.current.receiver,10200,7,60); point(v.rows[0].ap,10200,7,76);
    publish(10200);
    assert(c.core.snapshot.snapshot.validity_ms==700);
    assert(obs_coord_read(&c,&q,10899,true,&page)==OBS_SNAP_OK);
    assert(obs_coord_read(&c,&q,10900,true,&page)==OBS_SNAP_EXPIRED);
}
static void continuity_horizon(void)
{
    seeded();
    struct obs_inventory inv=v;
    inv.now_ms=inv.captured_ms=10001;
    inv.rows[0].capacity.observed_ms=10000;
    inv.rows[0].capacity.ttl_ms=101;
    assert(obs_coord_evaluate(&c,&inv,&decision)==OBS_REG_OK &&
        decision.status==OBS_DEC_WOULD_CONSIDER &&
        c.core.evaluated_horizon[0].validity_ms==100);
    /* New data does not renew the previous evaluation's horizon. */
    point(v.current.receiver,10101,6,60); point(v.rows[0].ap,10101,6,76);
    assert(c.core.evaluated_horizon[0].validity_ms==100);
    inv.now_ms=inv.captured_ms=inv.rows[0].capacity.observed_ms=10101;
    inv.rows[0].capacity.ttl_ms=5000;
    assert(obs_coord_evaluate(&c,&inv,&decision)==OBS_REG_OK &&
        decision.status==OBS_DEC_OBSERVE && decision.pairs==1 &&
        !c.core.decisions[0].qualified);
}
static void max_clients(void)
{
    setup();
    fresh(2000);
    census.client_count=OBS_REG_CLIENT_MAX;
    census.aps[0].associated=OBS_REG_CLIENT_MAX;
    for(unsigned int i=0;i<census.client_count;++i)
        census.clients[i]=(struct obs_census_client){.client=100u+i,
            .entry_lifetime=200u+i,.epoch=1,.receiver=census.aps[0].ap};
    assert(obs_coord_commit(&c,&census)==OBS_REG_CHANGED);
    publish(2000);
    assert(obs_coord_read(&c,&q,2000,true,&page)==OBS_SNAP_OK &&
        page.total==OBS_REG_CLIENT_MAX);
    /* Reordering identical current membership is not a new association. */
    fresh(3000);
    struct obs_census_client tmp=census.clients[0];
    census.clients[0]=census.clients[census.client_count-1u];
    census.clients[census.client_count-1u]=tmp;
    uint64_t generation=c.registry.generation;
    assert(obs_coord_commit(&c,&census)==OBS_REG_OK && c.registry.generation==generation);
    publish(3000);
    for(unsigned int i=0;i<OBS_REG_CLIENT_MAX;++i) assert(c.core.decisions[i].bound);
    assert(obs_coord_read(&c,&q,3000,true,&page)==OBS_SNAP_OK &&
        page.total==OBS_REG_CLIENT_MAX);
    before=c;
    assert(obs_coord_tick(&c,72,generation,1)==OBS_REG_RETRY);
    assert(!memcmp(&c,&before,sizeof(c)));
}
static void multi_candidate_horizon(void)
{
    setup(); fresh(1500);
    census.ap_count=3;
    census.aps[2]=(struct obs_census_ap){.ap={8,10,5180},.scope_id=12,
        .captured_ms=1500,.capture_id=1,.settled=true,.complete=true};
    assert(obs_coord_commit(&c,&census)==OBS_REG_CHANGED);
    v.generation=c.registry.generation;
    v.rows[0].capacity.generation=v.generation;
    v.count=2; v.rows[1]=v.rows[0];
    v.rows[1].ap=v.rows[1].capacity.ap=census.aps[2].ap;
    for(uint64_t id=1;id<=5;++id) {
        uint64_t now=id*2000;
        fresh(now); assert(obs_coord_commit(&c,&census)==OBS_REG_OK);
        point(v.current.receiver,now,id,60); point(v.rows[0].ap,now,id,76);
        point(v.rows[1].ap,now,id,68);
        v.now_ms=v.captured_ms=now;
        for(unsigned int j=0;j<v.count;++j) v.rows[j].capacity.observed_ms=now;
        assert(obs_coord_evaluate(&c,&v,&decision)==OBS_REG_OK);
    }
    assert(decision.status==OBS_DEC_WOULD_CONSIDER && decision.candidate_id==7);
    /* The losing comparable candidate expires first. */
    v.now_ms=v.captured_ms=10001;
    v.rows[1].capacity.ttl_ms=201;
    assert(obs_coord_evaluate(&c,&v,&decision)==OBS_REG_OK &&
        decision.candidate_id==7 && c.core.evaluated[0].validity_ms==200);
    /* Same-ms replacement is a new evaluation and cursor generation,
     * not permission to reuse previous public rows. */
    publish(10001);
    q.limit_present=true; q.limit=1;
    assert(obs_coord_read(&c,&q,10001,true,&page)==OBS_SNAP_OK && page.more);
    cursor=(struct obs_page_request){.cursor_present=true,.instance=page.instance,
        .generation=page.generation,.offset=page.next_offset};
    v.rows[1].capacity.busy_permille=900;
    v.rows[1].capacity.ttl_ms=101;
    assert(obs_coord_evaluate(&c,&v,&decision)==OBS_REG_OK &&
        decision.candidate_id==7 && c.core.evaluated[0].validity_ms==100);
    no_page(10001);
    assert(obs_coord_publish(&c,71,v.generation,10001)==OBS_SNAP_OK);
    assert(obs_coord_read(&c,&cursor,10001,true,&page)==OBS_SNAP_RETRY);
    assert(obs_coord_read(&c,&q,10100,true,&page)==OBS_SNAP_OK);
    assert(obs_coord_read(&c,&q,10101,true,&page)==OBS_SNAP_EXPIRED);
}
static void sticky_domain(void)
{
    seeded();
    struct obs_inventory inv=v;
    inv.now_ms=inv.captured_ms=10001;
    inv.rows[0].capacity.observed_ms=10000;
    inv.rows[0].capacity.ttl_ms=101;
    assert(obs_coord_evaluate(&c,&inv,&decision)==OBS_REG_OK &&
        c.core.evaluated_horizon[0].validity_ms==100);
    inv.now_ms=inv.captured_ms=inv.rows[0].capacity.observed_ms=10101;
    inv.rows[0].capacity.ttl_ms=5000;
    inv.comparison_domain=inv.rows[0].comparison_domain=99;
    assert(obs_coord_evaluate(&c,&inv,&decision)==OBS_REG_OK &&
        decision.status==OBS_DEC_INSUFFICIENT && decision.reason==OBS_DEC_R_CONTEXT &&
        c.core.decisions[0].blocked);
    fresh(13000); assert(obs_coord_commit(&c,&census)==OBS_REG_OK);
    inv.now_ms=inv.captured_ms=inv.rows[0].capacity.observed_ms=13000;
    inv.rows[0].capacity.ttl_ms=1;
    assert(obs_coord_evaluate(&c,&inv,&decision)==OBS_REG_OK && c.core.decisions[0].blocked);
    inv.now_ms=inv.captured_ms=inv.rows[0].capacity.observed_ms=13001;
    inv.comparison_domain=inv.rows[0].comparison_domain=11;
    assert(obs_coord_evaluate(&c,&inv,&decision)==OBS_REG_OK &&
        decision.reason==OBS_DEC_R_CONTEXT && c.core.decisions[0].blocked);
}
static void near_max_clock(void)
{
    memset(&c,0,sizeof(c)); memset(&q,0,sizeof(q));
    assert(obs_coord_init(&c,71,UINT64_MAX-2000)==OBS_REG_OK);
    census=(struct obs_census){.session=71,.generation=1,.topology_complete=true,
        .topology_id=1,.now_ms=UINT64_MAX-1000,.topology_ms=UINT64_MAX-1000};
    assert(obs_coord_commit(&c,&census)==OBS_REG_CHANGED);
    assert(obs_coord_publish(&c,71,2,UINT64_MAX-1)==OBS_SNAP_OK);
    before=c;
    assert(obs_coord_read(&c,&q,UINT64_MAX,true,&page)==OBS_SNAP_OK &&
        page.validity_ms==4001);
    assert(!memcmp(&c,&before,sizeof(c)));
}
static void collection_and_conflict(void)
{
    seeded();
    struct obs_input x={.observed=v.current,.current=v.current,.source=OBS_DOWNLINK_BEACON,
        .now_ms=10100,.collected_ms=10100,.collection_ttl_ms=600,
        .rf_ms=10100,.rf_ttl_ms=30000,.rf_id=6,.present=true,.collection_time_present=true,
        .replay_verified=true,.rf_time_present=true,.rcpi=60,.rsni=40,
        .rcpi_present=true,.rsni_present=true,.compatible_report=true};
    assert(obs_coord_ingest(&c,2,6,&x)==OBS_H_OK);
    struct obs_input ref=x;
    x.current.target=x.observed.target=v.rows[0].ap; x.rcpi=76; x.collection_ttl_ms=30000;
    assert(obs_coord_ingest(&c,2,6,&x)==OBS_H_OK);
    publish(10100);
    assert(c.core.snapshot.snapshot.validity_ms==600);
    assert(obs_coord_read(&c,&q,10699,true,&page)==OBS_SNAP_OK);
    assert(obs_coord_read(&c,&q,10700,true,&page)==OBS_SNAP_EXPIRED);
    /* Same capture, same original time, changed value: contradiction,
     * not a replacement or new independent RF observation. */
    ref.now_ms=10101; ref.rcpi=61;
    assert(obs_coord_ingest(&c,2,6,&ref)==OBS_H_INVALID);
    erased(); no_page(10101);
}
static void history_capacity(void)
{
    setup(); fresh(2000);
    census.client_count=OBS_REG_CLIENT_MAX;
    census.aps[0].associated=OBS_REG_CLIENT_MAX;
    for(unsigned int i=0;i<census.client_count;++i)
        census.clients[i]=(struct obs_census_client){.client=100u+i,
            .entry_lifetime=200u+i,.epoch=1,.receiver=census.aps[0].ap};
    assert(obs_coord_commit(&c,&census)==OBS_REG_CHANGED);
    uint64_t gen=c.registry.generation;
    struct obs_input x={0};
    for(unsigned int i=0;i<census.client_count;++i) {
        const struct obs_census_client *cl=&census.clients[i];
        x=(struct obs_input){.current={.session=71,.client=cl->client,
            .lifecycle=cl->entry_lifetime,.epoch=cl->epoch,.receiver=cl->receiver,
            .target=cl->receiver,.settled=true,.associated=true,.local_scope=true},
            .now_ms=2000,.collected_ms=2000,.collection_ttl_ms=5000,
            .present=true,.collection_time_present=true,.signal_present=true,.uplink_dbm=-65};
        x.observed=x.current;
        x.source=OBS_UPLINK_EVENT;
        assert(obs_coord_ingest(&c,gen,1,&x)==OBS_H_COLLECTION_ONLY);
        x.source=OBS_UPLINK_AVG;
        assert(obs_coord_ingest(&c,gen,1,&x)==OBS_H_COLLECTION_ONLY);
        x.signal_present=false; x.rcpi=60; x.rsni=40;
        x.rcpi_present=x.rsni_present=x.compatible_report=true;
        x.source=OBS_DOWNLINK_BEACON;
        assert(obs_coord_ingest(&c,gen,1,&x)==OBS_H_COLLECTION_ONLY);
        x.source=OBS_DOWNLINK_LINK;
        assert(obs_coord_ingest(&c,gen,1,&x)==OBS_H_COLLECTION_ONLY);
    }
    assert(c.core.history.used==OBS_HISTORY_SLOTS);
    publish(2000);
    assert(obs_coord_read(&c,&q,2000,true,&page)==OBS_SNAP_OK);
    x.source=OBS_DOWNLINK_BEACON;
    x.current.target=x.observed.target=census.aps[1].ap;
    assert(obs_coord_ingest(&c,gen,1,&x)==OBS_H_FULL);
    erased(); no_page(2000);
}
int main(void)
{
    changed(); puts("PASS coordinator changed census clears actual history/qualified decision/snapshot and fences stale writers/cursors");
    invalidated(); puts("PASS coordinator explicit invalidation synchronously erases dependents and admits fresh generation");
    malformed(); puts("PASS coordinator invalid/incomplete current census revokes all dependent evidence");
    expired(); puts("PASS coordinator expiry read is immutable; writer revokes populated and empty census at exact TTL");
    terminals(); puts("PASS coordinator stale clock writer isolated; current rollback and counter exhaustion terminally erase all stores");
    evaluated_only(); puts("PASS coordinator publishes only actual same-batch evaluations; no caller relabel or repeated renewal");
    horizon(); puts("PASS coordinator bounds publication by original RF suffix and capacity exclusion; exact expiry and immutable reads");
    continuity_horizon(); puts("PASS coordinator expired evaluation horizon resets qualified dwell despite fresh same-generation evidence");
    max_clients(); puts("PASS coordinator 32 current clients, stable membership reorder and wrong-session writer isolation");
    multi_candidate_horizon(); puts("PASS nonwinning comparable and excluded capacity bound same-ms replacement and old cursor");
    sticky_domain(); puts("PASS expired dependency horizon cannot erase sticky same-generation comparison domain fence");
    near_max_clock(); puts("PASS coordinator near UINT64_MAX freshness uses subtraction without overflow");
    collection_and_conflict(); puts("PASS coordinator original collection TTL independently bounds RF and conflicting capture revokes all");
    history_capacity(); puts("PASS coordinator 128 occupied history streams and overflow revoke qualified publication state");
    printf("PASS offline coordinator bytes=%zu\n",sizeof(c));
    return 0;
}
