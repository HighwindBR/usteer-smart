/* SPDX-License-Identifier: GPL-2.0-only */
#include "../observer/decision.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct obs_history h;
static struct obs_inventory v;
static struct obs_decision_state s;
static void setup(void)
{
    memset(&h,0,sizeof(h)); memset(&s,0,sizeof(s));
    v=(struct obs_inventory){
        .current={.session=1,.client=2,.lifecycle=3,.epoch=4,
            .receiver={5,6,2462},.target={5,6,2462},
            .settled=true,.associated=true,.local_scope=true},
        .generation=1,.ttl_ms=5000,.scope_id=12,.comparison_domain=11,
        .complete=true,.count=1,
        .rows={{.ap={7,9,5745},.scope_id=12,.comparison_domain=11,
            .local=OBS_FACT_YES,.capable=OBS_FACT_YES,
            .capacity={.source=OBS_CAP_BOUND_REPLAY,.ap={7,9,5745},.generation=1,
                .scope_id=12,.ttl_ms=5000,.associated=2,.admission_limit=16,
                .busy_permille=200,.count_known=true,.busy_known=true}}}
    };
    assert(obs_history_begin(&h,1,1,0)==OBS_H_OK);
}
static void tick(uint64_t now)
{
    v.now_ms=v.captured_ms=v.rows[0].capacity.observed_ms=now;
}
static void point(struct obs_ap ap,uint64_t now,uint64_t id,uint16_t rcpi)
{
    struct obs_input x={.current=v.current,.observed=v.current,
        .source=OBS_DOWNLINK_BEACON,.now_ms=now,.collected_ms=now,
        .collection_ttl_ms=30000,.rf_ms=now,.rf_ttl_ms=30000,.rf_id=id,
        .present=true,.collection_time_present=true,.replay_verified=true,
        .rf_time_present=true,.rcpi=rcpi,.rsni=40,.rcpi_present=true,
        .rsni_present=true,.compatible_report=true};
    x.current.target=x.observed.target=ap;
    assert(obs_history_ingest(&h,v.generation,id,&x)==OBS_H_OK);
}
static void pair(uint64_t now,uint64_t id,uint16_t a,uint16_t b)
{
    point(v.current.receiver,now,id,a);
    point(v.rows[0].ap,now,id,b);
    tick(now);
}
static struct obs_decision decide(void){return obs_decide(&s,&h,&v,true);}
static void warm(uint16_t a,uint16_t b)
{
    pair(1000,1,a,b); pair(3000,2,a,b); pair(5000,3,a,b);
}
static void positive(void)
{
    struct obs_decision o;
    static struct obs_history before;
    setup(); warm(60,76);
    before=h;
    o=decide(); assert(o.status==OBS_DEC_OBSERVE && o.pairs==1 && !o.sustained_ms);
    assert(!memcmp(&before,&h,sizeof(h)));
    for(uint64_t i=5001;i<=6000;i++){
        tick(i); o=decide();
        assert(o.status==OBS_DEC_OBSERVE && o.pairs==1 && !o.sustained_ms);
    }
    pair(7000,4,60,76);
    o=decide(); assert(o.status==OBS_DEC_OBSERVE && o.pairs==2 && o.sustained_ms==2000);
    pair(9000,5,60,76);
    o=decide(); assert(o.status==OBS_DEC_WOULD_CONSIDER && o.pairs==3 &&
        o.sustained_ms==4000 && o.delta_x4==32);
    tick(9001); o=decide(); assert(o.status==OBS_DEC_WOULD_CONSIDER &&
        o.reason==OBS_DEC_R_REPEATED && o.sustained_ms==4000);
    tick(14000); o=decide(); assert(o.status==OBS_DEC_OBSERVE &&
        o.reason==OBS_DEC_R_TEMPORAL && !o.pairs);
}
static void hysteresis(void)
{
    struct obs_decision o;
    setup(); warm(60,75);
    o=decide(); assert(o.status==OBS_DEC_STAY && !o.pairs);
    setup(); warm(60,76); decide();
    pair(7000,4,60,76); decide(); pair(9000,5,60,76);
    assert(decide().status==OBS_DEC_WOULD_CONSIDER);
    for(uint64_t id=6;id<=10;id++){
        pair(9000+(id-5)*1000,id,60,70);
        assert(decide().status==OBS_DEC_WOULD_CONSIDER);
    }
    for(uint64_t id=11;id<=15;id++){
        pair(9000+(id-5)*1000,id,60,69);
        o=decide();
    }
    assert(o.status==OBS_DEC_STAY && !o.pairs);
    setup(); warm(60,100);
    pair(7000,4,90,100);
    o=decide(); assert(o.status==OBS_DEC_OBSERVE && o.reason==OBS_DEC_R_VARIABILITY);
}
static void resets(void)
{
    struct obs_decision o;
    setup(); warm(60,100); decide();
    pair(7000,4,60,100); decide();
    assert(obs_decide(&s,&h,&v,false).reason==OBS_DEC_R_DISABLED);
    pair(9000,5,60,100);
    assert(decide().pairs==1);
    v.complete=false;
    o=decide(); assert(o.status==OBS_DEC_INSUFFICIENT && !o.pairs);
    v.complete=true; assert(decide().pairs==1);
    v.count=0;
    assert(decide().status==OBS_DEC_NO_CANDIDATE);
    v.count=1; assert(decide().pairs==1);
    v.comparison_domain++;
    assert(decide().reason==OBS_DEC_R_CONTEXT);
    v.comparison_domain--;
    assert(decide().reason==OBS_DEC_R_CONTEXT);
    assert(obs_history_begin(&h,1,2,9000)==OBS_H_OK);
    v.generation=v.rows[0].capacity.generation=2;
    pair(10000,1,60,100);
    assert(decide().reason==OBS_DEC_R_TEMPORAL);
    tick(9999); assert(decide().reason==OBS_DEC_R_CLOCK);
    tick(11000); assert(decide().reason==OBS_DEC_R_CLOCK);
    assert(obs_history_begin(&h,2,3,0)==OBS_H_OK);
    v.current.session=2; v.generation=v.rows[0].capacity.generation=3;
    pair(1000,1,60,100);
    assert(decide().reason==OBS_DEC_R_TEMPORAL);
}
static void discontinuity(void)
{
    struct obs_decision o;
    setup(); warm(60,100); decide();
    pair(6000,4,60,100); pair(7000,5,60,100);
    o=decide(); assert(o.status==OBS_DEC_OBSERVE &&
        o.reason==OBS_DEC_R_DISCONTINUITY && o.pairs==1);
    setup();
    for(uint64_t id=1;id<=8;id++) pair(id*1000,id,60,100);
    assert(decide().pairs==1);
    point(v.current.receiver,9000,9,60); tick(9000);
    o=decide(); assert(o.status==OBS_DEC_OBSERVE && o.reason==OBS_DEC_R_UNPAIRED && o.pairs==1);
    point(v.rows[0].ap,9000,9,100); tick(9000);
    o=decide(); assert(o.status==OBS_DEC_OBSERVE && o.pairs==2);
}
static void obsolete_generation(void)
{
    struct obs_decision o;
    setup(); warm(60,100); decide();
    pair(7000,4,60,100); decide(); pair(9000,5,60,100);
    assert(decide().status==OBS_DEC_WOULD_CONSIDER);
    v.generation=0;
    o=decide(); assert(o.status==OBS_DEC_INSUFFICIENT && o.reason==OBS_DEC_R_CONTEXT);
    v.generation=1;
    o=decide(); assert(o.status==OBS_DEC_OBSERVE && o.pairs==1 && !o.sustained_ms);
}
static void lost_hysteresis(void)
{
    struct obs_decision o;
    setup(); warm(60,76); decide();
    pair(7000,4,60,76); decide(); pair(9000,5,60,76);
    assert(decide().status==OBS_DEC_WOULD_CONSIDER);
    for(uint64_t id=6;id<=10;id++){
        pair(9000+(id-5)*1000,id,60,70);
        assert(decide().status==OBS_DEC_WOULD_CONSIDER);
    }
    /* Skip evaluation of one pair. The existing qualification is lost,
     * and the 5 dB exit margin cannot seed a new qualifying run. */
    pair(15000,11,60,70); pair(16000,12,60,70);
    o=decide();
    assert(o.status==OBS_DEC_STAY && !o.pairs && !o.sustained_ms);
}
static void candidate_switch(void)
{
    struct obs_decision o;
    setup(); v.count=2;
    v.rows[1]=v.rows[0]; v.rows[1].ap.id=8;
    v.rows[1].capacity.ap=v.rows[1].ap;
    for(uint64_t id=1;id<=5;id++){
        uint64_t now=id*2000;
        pair(now,id,60,100);
        point(v.rows[1].ap,now,id,100);
        v.rows[1].capacity.observed_ms=now;
        if(id>=3) o=decide();
    }
    assert(o.status==OBS_DEC_WOULD_CONSIDER && o.candidate_id==7);
    v.rows[0].capable=OBS_FACT_NO;
    o=decide();
    assert(o.status==OBS_DEC_OBSERVE && o.candidate_id==8 &&
        o.pairs==1 && !o.sustained_ms);
}
static void legacy(void)
{
    struct obs_legacy_signal_input x={.signals_known=true,.thresholds_known=true,
        .current_freq=2462,.target_freq=5745,.diff_threshold=8,
        .current_dbm=-50,.target_dbm=-60,.current_band_min_dbm=-65,
        .target_band_min_dbm=-65};
    assert(obs_legacy_signal_compare(&x)==OBS_LEGACY_SIGNAL_AND_BAND);
    x.current_freq=5745; x.target_freq=2462;
    x.current_dbm=-60; x.target_dbm=-40;
    assert(obs_legacy_signal_compare(&x)==OBS_LEGACY_NO_PREFERENCE);
    x.current_freq=5180; x.target_freq=5745;
    x.current_dbm=-70; x.target_dbm=-62;
    assert(obs_legacy_signal_compare(&x)==OBS_LEGACY_NO_PREFERENCE);
    x.target_dbm=-61;
    assert(obs_legacy_signal_compare(&x)==OBS_LEGACY_SIGNAL);
    x.signals_known=false;
    assert(obs_legacy_signal_compare(&x)==OBS_LEGACY_NOT_EVALUATED);
}
int main(void)
{
    positive(); puts("PASS sustained paired RF, 1000 repeated evaluations and expiry");
    hysteresis(); puts("PASS entry/exit thresholds and variability guard");
    resets(); puts("PASS disable, incomplete/empty, domain, generation and clock resets");
    discontinuity(); puts("PASS skipped pairs, one-sided update and paired recovery");
    obsolete_generation(); puts("PASS obsolete generation cannot preserve qualified recommendation");
    lost_hysteresis(); puts("PASS discontinuity requires entry margin again");
    candidate_switch(); puts("PASS candidate switch cannot inherit prior qualification");
    legacy(); puts("PASS frozen legacy signal-subrule reference controls (not action)");
    printf("decision_state_bytes=%zu decision_bytes=%zu comparison_bytes=%zu\n",
        sizeof(s),sizeof(struct obs_decision),sizeof(struct obs_comparison));
    return 0;
}
