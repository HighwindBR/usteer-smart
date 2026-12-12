/* SPDX-License-Identifier: GPL-2.0-only */
#include "../observer/candidates.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct obs_history h;
static struct obs_inventory v;
static struct obs_candidate candidate(uint64_t id)
{
    return (struct obs_candidate){
        .ap={id,9,5745}, .scope_id=12, .comparison_domain=11,
        .local=OBS_FACT_YES,.capable=OBS_FACT_YES,
        .capacity={.source=OBS_CAP_BOUND_REPLAY,.ap={id,9,5745},
            .generation=1,.scope_id=12,.observed_ms=3000,.ttl_ms=5000,
            .associated=2,.admission_limit=16,.busy_permille=200,
            .count_known=true,.busy_known=true}
    };
}
static void setup(void)
{
    memset(&h,0,sizeof(h));
    v=(struct obs_inventory){
        .current={.session=1,.client=2,.lifecycle=3,.epoch=4,
            .receiver={5,6,2462},.target={5,6,2462},
            .settled=true,.associated=true,.local_scope=true},
        .generation=1,.now_ms=4000,.captured_ms=3000,.ttl_ms=5000,
        .scope_id=12,.comparison_domain=11,.complete=true,.count=1
    };
    v.rows[0]=candidate(7);
    assert(obs_history_begin(&h,1,1,0)==OBS_H_OK);
}
static void point(struct obs_ap ap, uint64_t now, uint64_t id, uint16_t rcpi,
                  bool verified)
{
    struct obs_input x={
        .current=v.current,.observed=v.current,.source=OBS_DOWNLINK_BEACON,
        .now_ms=now,.collected_ms=now,.collection_ttl_ms=5000,
        .rf_ms=now,.rf_ttl_ms=5000,.rf_id=verified?id:0,
        .present=true,.collection_time_present=true,
        .replay_verified=verified,.rf_time_present=verified,
        .rcpi=rcpi,.rsni=40,.rcpi_present=true,.rsni_present=true,
        .compatible_report=true
    };
    x.current.target=x.observed.target=ap;
    assert(obs_history_ingest(&h,1,id,&x)==(verified?OBS_H_OK:OBS_H_COLLECTION_ONLY));
}
static struct obs_comparison compare(void)
{
    return obs_compare_candidates(&h,&v);
}
static void pair(uint16_t a,uint16_t b)
{
    for(uint64_t i=1;i<=3;i++){
        point(v.current.receiver,i*1000,i,a,true);
        point(v.rows[0].ap,i*1000,i,b,true);
    }
}
static void positive(void)
{
    struct obs_comparison o;
    static struct obs_history before;
    setup(); pair(60,100);
    before=h;
    o=compare();
    assert(o.status==OBS_COMPARE_COMPARABLE && o.best_id==7 &&
           o.best_delta_x4==80 && o.comparable_count==1);
    assert(o.rows[0].reference_median_x4==-320 && o.rows[0].target_median_x4==-240 &&
           o.rows[0].rf_count==3);
    assert(!memcmp(&before,&h,sizeof(h)));
    setup(); pair(100,60);
    o=compare(); assert(o.status==OBS_COMPARE_COMPARABLE && o.best_delta_x4==-80);
    setup(); pair(100,100);
    o=compare(); assert(o.status==OBS_COMPARE_COMPARABLE && !o.best_delta_x4);
}
static void missing(void)
{
    struct obs_comparison o;
    setup();
    point(v.current.receiver,3000,1,40,true);
    o=compare(); assert(o.status==OBS_COMPARE_INSUFFICIENT && !o.best_id &&
        (o.reasons&OBS_CMP_TARGET_RF));
    setup();
    point(v.current.receiver,3000,1,40,false);
    point(v.rows[0].ap,3000,1,120,false);
    o=compare(); assert(o.status==OBS_COMPARE_INSUFFICIENT &&
        (o.reasons&OBS_CMP_REFERENCE_RF) && (o.reasons&OBS_CMP_TARGET_RF));
    setup(); pair(60,100); v.now_ms=8000; v.captured_ms=7000;
    v.rows[0].capacity.observed_ms=7000;
    o=compare(); assert(o.status==OBS_COMPARE_INSUFFICIENT &&
        (o.reasons&OBS_CMP_TARGET_RF));
    setup(); point(v.current.receiver,1000,1,60,true);
    point(v.rows[0].ap,3000,1,100,true);
    o=compare(); assert(o.status==OBS_COMPARE_INSUFFICIENT && (o.reasons&OBS_CMP_WINDOW));
}
static void inventory(void)
{
    struct obs_comparison o;
    setup(); v.count=0; o=compare();
    assert(o.status==OBS_COMPARE_NO_CANDIDATE && !o.best_id);
    v.complete=false; o=compare(); assert(o.status==OBS_COMPARE_INSUFFICIENT);
    setup(); pair(60,100); v.complete=false;
    o=compare(); assert(o.status==OBS_COMPARE_INSUFFICIENT &&
        o.comparable_count==1 && !o.best_id && !o.best_delta_x4);
    v.complete=true; v.count=OBS_CANDIDATE_MAX+1u;
    o=compare(); assert(o.status==OBS_COMPARE_INSUFFICIENT && !o.count);
    v.count=2; v.rows[1]=v.rows[0];
    o=compare(); assert(o.status==OBS_COMPARE_INSUFFICIENT && (o.reasons&OBS_CMP_IDENTITY));
    v.count=1; v.rows[0].ap=v.current.receiver;
    o=compare(); assert(o.status==OBS_COMPARE_INSUFFICIENT && (o.reasons&OBS_CMP_IDENTITY));
    setup(); v.captured_ms=4001;
    assert(compare().reasons==OBS_CMP_INVENTORY_AGE);
    setup(); v.now_ms=8000;
    assert(compare().reasons==OBS_CMP_INVENTORY_AGE);
    setup(); pair(60,100); h.rejected_capacity=1;
    o=compare(); assert(o.status==OBS_COMPARE_INSUFFICIENT && (o.reasons&OBS_CMP_HISTORY_FULL));
}
static void constraints(void)
{
    struct obs_comparison o;
    setup(); pair(60,100);
    v.rows[0].local=OBS_FACT_UNKNOWN;
    assert(compare().reasons==OBS_CMP_SCOPE);
    v.rows[0].local=OBS_FACT_NO;
    assert(compare().status==OBS_COMPARE_NO_CANDIDATE);
    v.rows[0].local=OBS_FACT_YES; v.rows[0].scope_id=99;
    assert(compare().status==OBS_COMPARE_NO_CANDIDATE);
    v.rows[0]=candidate(7); v.rows[0].capable=OBS_FACT_UNKNOWN;
    assert(compare().reasons==OBS_CMP_CAPABILITY);
    v.rows[0].capable=OBS_FACT_NO;
    assert(compare().status==OBS_COMPARE_NO_CANDIDATE);
    v.rows[0]=candidate(7); v.rows[0].capacity.source=OBS_CAP_UNKNOWN;
    assert(compare().reasons==OBS_CMP_CAPACITY);
    v.rows[0]=candidate(7); v.rows[0].capacity.busy_permille=800;
    o=compare(); assert(o.status==OBS_COMPARE_NO_CANDIDATE && o.rows[0].reasons==OBS_CMP_BUSY);
    v.rows[0].capacity.busy_permille=1001;
    assert(compare().reasons==OBS_CMP_CAPACITY);
    v.rows[0]=candidate(7); v.rows[0].capacity.associated=16;
    assert(compare().status==OBS_COMPARE_NO_CANDIDATE);
    v.rows[0]=candidate(7); v.rows[0].capacity.observed_ms=4001;
    assert(compare().reasons==OBS_CMP_CAPACITY);
    v.rows[0]=candidate(7); v.rows[0].comparison_domain=99;
    assert(compare().reasons==OBS_CMP_DOMAIN);
    v.rows[0]=candidate(7); v.rows[0].ap.frequency_mhz=5955;
    assert(compare().reasons==OBS_CMP_IDENTITY);
    v.rows[0]=candidate(7); v.rows[0].ap.generation++;
    assert(compare().reasons==OBS_CMP_IDENTITY);
    setup(); v.rows[0].ap.frequency_mhz=5955;
    assert(compare().reasons==OBS_CMP_FREQUENCY);
    v.rows[0]=candidate(7); v.generation++;
    assert(compare().reasons==OBS_CMP_CONTEXT);
}
static void ties(void)
{
    struct obs_comparison o;
    setup(); v.count=OBS_CANDIDATE_MAX;
    for(unsigned int i=0;i<v.count;i++) v.rows[i]=candidate(20u-i);
    point(v.current.receiver,3000,1,60,true);
    for(unsigned int i=0;i<v.count;i++) point(v.rows[i].ap,3000,1,100,true);
    o=compare();
    assert(o.status==OBS_COMPARE_COMPARABLE && o.comparable_count==8 &&
        o.best_id==13 && o.best_delta_x4==80);
    for(unsigned int i=0;i<o.count;i++) assert(o.rows[i].ap.id==13u+i);
    v.rows[2].comparison_domain=99;
    o=compare(); assert(o.status==OBS_COMPARE_INSUFFICIENT && !o.best_id &&
        o.comparable_count==7 && o.unknown_count==1);
}
static void provenance_conflicts(void)
{
    struct obs_comparison o;
    setup(); pair(60,100);
    /* Even when nothing is comparable, an obsolete association cannot
     * assert that no alternative exists in the current generation. */
    v.current.lifecycle++; v.count=0;
    o=compare(); assert(o.status==OBS_COMPARE_INSUFFICIENT &&
        (o.reasons&OBS_CMP_CONTEXT));
    setup(); pair(60,100);
    v.current.epoch++; v.rows[0].capable=OBS_FACT_NO;
    o=compare(); assert(o.status==OBS_COMPARE_INSUFFICIENT &&
        (o.reasons&OBS_CMP_CONTEXT));
    setup(); pair(60,100);
    v.rows[0].ap.generation++; v.rows[0].capable=OBS_FACT_NO;
    o=compare(); assert(o.status==OBS_COMPARE_INSUFFICIENT &&
        (o.reasons&OBS_CMP_IDENTITY));
    setup(); pair(60,100);
    v.rows[0].capacity.observed_ms=v.captured_ms+1;
    o=compare(); assert(o.status==OBS_COMPARE_INSUFFICIENT &&
        (o.reasons&OBS_CMP_CAPACITY));
    v.rows[0]=candidate(7); v.rows[0].capacity.ap.id=8;
    assert(compare().reasons==OBS_CMP_CAPACITY);
    v.rows[0]=candidate(7); v.rows[0].capacity.ap.generation++;
    assert(compare().reasons==OBS_CMP_CAPACITY);
    v.rows[0]=candidate(7); v.rows[0].capacity.generation++;
    assert(compare().reasons==OBS_CMP_CAPACITY);
    v.rows[0]=candidate(7); v.rows[0].capacity.scope_id=99;
    assert(compare().reasons==OBS_CMP_CAPACITY);
    v.rows[0]=candidate(7); v.rows[0].capacity.count_known=false;
    assert(compare().reasons==OBS_CMP_CAPACITY);
    v.rows[0]=candidate(7); v.rows[0].capacity.busy_known=false;
    assert(compare().reasons==OBS_CMP_CAPACITY);
    v.rows[0]=candidate(7); v.rows[0].capacity.associated=0;
    v.rows[0].capacity.busy_permille=0;
    assert(compare().status==OBS_COMPARE_COMPARABLE);
    v.rows[0].capacity.ttl_ms=1000;
    assert(compare().reasons==OBS_CMP_CAPACITY);
    /* The exact same stored association remains readable after rejection. */
    v.rows[0]=candidate(7);
    assert(compare().status==OBS_COMPARE_COMPARABLE);
}

static void directions(void)
{
    struct obs_input x;
    struct obs_comparison o;
    setup();
    x=(struct obs_input){.current=v.current,.observed=v.current,
        .source=OBS_UPLINK_AVG,.now_ms=3000,.collected_ms=3000,.collection_ttl_ms=5000,
        .rf_ms=3000,.rf_id=1,.rf_ttl_ms=5000,.rf_time_present=true,.replay_verified=true,
        .present=true,.collection_time_present=true,.signal_present=true,.uplink_dbm=-90};
    assert(obs_history_ingest(&h,1,1,&x)==OBS_H_OK);
    point(v.rows[0].ap,3000,1,120,true);
    o=compare();
    assert(o.status==OBS_COMPARE_INSUFFICIENT && o.reasons==OBS_CMP_REFERENCE_RF);
    x.source=OBS_DOWNLINK_LINK;
    x.signal_present=false; x.rcpi_present=x.rsni_present=true;
    x.rcpi=60; x.rsni=40; x.compatible_report=true;
    assert(obs_history_ingest(&h,1,1,&x)==OBS_H_OK);
    o=compare();
    assert(o.status==OBS_COMPARE_INSUFFICIENT && o.reasons==OBS_CMP_REFERENCE_RF);
    point(v.current.receiver,3000,1,60,true);
    assert(compare().status==OBS_COMPARE_COMPARABLE);
    /* Unknown newer RF capture cannot lend credit from a historical window. */
    point(v.rows[0].ap,4000,2,120,false);
    assert(compare().reasons==OBS_CMP_TARGET_RF);
}

int main(void)
{
    positive(); puts("PASS matched Beacon pairs, positive/negative/tie delta and const history");
    missing(); puts("PASS weak current only, unknown RF, stale and skewed windows");
    inventory(); puts("PASS complete/partial/oversized/duplicate inventory, age and history saturation");
    constraints(); puts("PASS scope, capability, capacity, congestion, domain, frequency and generation");
    ties(); puts("PASS eight candidates, stable opaque-ID tie and unresolved alternative blocks ranking");
    provenance_conflicts(); puts("PASS stale association, AP identity and capacity snapshot provenance");
    directions(); puts("PASS uplink/Link not Beacon substitutes, unknown newer capture cannot borrow RF");
    printf("inventory_bytes=%zu comparison_bytes=%zu\n",sizeof(v),sizeof(struct obs_comparison));
    return 0;
}
