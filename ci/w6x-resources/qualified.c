/* SPDX-License-Identifier: GPL-2.0-only */
/* Offline qualified algorithm benchmark; synthetic authority and RF only.
 * No daemon, no ubus, no physical interfaces. Reuse replay producer and
 * explicit uninterrupted synthetic lease renewal, never a runtime option. */
#define _POSIX_C_SOURCE 200809L
#include "../../tests/observer_lease_replay_fixture.h"
#include <inttypes.h>
#include <time.h>
#include <sys/resource.h>

static uint64_t ns(clockid_t clock)
{
    struct timespec t;
    assert(!clock_gettime(clock,&t));
    assert(t.tv_sec>=0 && t.tv_nsec>=0);
    return (uint64_t)t.tv_sec*UINT64_C(1000000000)+(uint64_t)t.tv_nsec;
}
static void sample(const char *profile,unsigned round)
{
    FILE *f=fopen("/proc/self/smaps_rollup","r");
    assert(f);
    char line[256];
    unsigned long rss=0,pss=0,dirty=0,clean=0;
    unsigned found=0;
    while(fgets(line,sizeof(line),f)) {
        if(sscanf(line,"Rss: %lu kB",&rss)==1) found|=1;
        if(sscanf(line,"Pss: %lu kB",&pss)==1) found|=2;
        if(sscanf(line,"Private_Dirty: %lu kB",&dirty)==1) found|=4;
        if(sscanf(line,"Private_Clean: %lu kB",&clean)==1) found|=8;
    }
    assert(!ferror(f) && found==15);
    assert(!fclose(f));
    struct rusage u;
    assert(!getrusage(RUSAGE_SELF,&u));
    printf("QUALIFIED MEMORY %s %u rss=%lu pss=%lu private_dirty=%lu private_clean=%lu maxrss=%ld\n",
        profile,round,rss,pss,dirty,clean,u.ru_maxrss);
}
static void max_setup(void)
{
    memset(&s,0,sizeof(s)); memset(&a,0,sizeof(a)); memset(&d,0,sizeof(d));
    memset(&c,0,sizeof(c)); memset(&p,0,sizeof(p)); memset(&owner,0,sizeof(owner));
    a=(struct obs_continuity_authority){.session=OBS_TEST_LEASE_SESSION,.config=3,.gap=4,.scope_token=42,
        .count=OBS_REG_AP_MAX,.verified=true,.event_continuity=true};
    c=(struct obs_closed_scope){.session=OBS_TEST_LEASE_SESSION,.config=3,.gap=4,.revision=6,
        .count=OBS_REG_AP_MAX,.authoritative=true,.continuous=true,.topology_id=1,.topology_ms=100};
    assert(obs_discovery_begin(&d,OBS_TEST_LEASE_SESSION,3,100,true));
    for(unsigned i=0;i<OBS_REG_AP_MAX;++i) {
        a.members[i]=(struct obs_continuity_member){.ap=i+1,.peer=i+10,.scope_id=42};
        c.members[i]=(struct obs_scope_member){.fence={OBS_TEST_LEASE_SESSION,i+1,i+100,3,4,6,i+10,2462},.scope_id=42};
        assert(obs_discovery_note(&d,i+10) && obs_discovery_bind(&d,i+10,i+1));
    }
    assert(obs_discovery_finish(&d,OBS_TEST_LEASE_SESSION,3,110,true,OBS_REG_AP_MAX));
    assert(obs_continuity_bind(&s,&a,&d,110));
    assert(obs_lease_coord_init(&owner,&s,&d,110)==OBS_REG_OK);
}
/* Only synthetic producer inputs: two distinct clients per AP.
 * No writes to owner, history, decisions, proof or snapshot fields. */
static void max_records(uint64_t now)
{
    for(unsigned i=0;i<OBS_REG_AP_MAX;++i) {
        struct obs_completed_fence f=c.members[i].fence;
        uint64_t captured=now-1u-(OBS_REG_AP_MAX-1u-i)*5u;
        struct obs_life_entry rows[2];
        struct obs_req_stage req={.binding={.session=f.session,.ap=f.ap,.context=f.context,
            .config=f.config,.gap=f.gap,.peer=f.peer,.seq=1},.ticket=p.serial+1,
            .issued_ms=captured-1,.captured_ms=captured,.revision=f.revision,.seen=true,.staged=true,.count=2};
        for(unsigned j=0;j<2;++j) {
            unsigned k=2*i+j;
            rows[j]=(struct obs_life_entry){.id=200u+k,.client=300u+k,.epoch=400u+k,.ap=f.ap};
            req.ids[j]=rows[j].id;
        }
        assert(obs_completed_record(&p,&req,f,captured+1,rows));
        enum obs_continuity_status rc=obs_continuity_observe(&s,&d,&p,&c,42,p.serial,captured+1);
        if(i+1==OBS_REG_AP_MAX) assert(rc==OBS_CONT_OK);
        else assert(rc==OBS_CONT_WAIT || rc==OBS_CONT_REPLAY);
    }
}
static void renew(bool large,uint64_t now)
{
    if(large) max_records(now);
    else { record(0,now-101); record(1,now-1); }
    assert(direct(now)==OBS_REG_CHANGED && g.evaluation_generation==2);
}
static struct obs_input observation(struct obs_registered_context ctx,struct obs_ap target,
    uint64_t now,uint64_t rf,uint16_t rcpi)
{
    struct obs_input x={.observed=ctx.context,.current=ctx.context,
        .source=OBS_DOWNLINK_BEACON,.now_ms=now,.collected_ms=now,.collection_ttl_ms=30000,
        .rf_ms=now,.rf_ttl_ms=30000,.rf_id=rf,.present=true,.collection_time_present=true,
        .replay_verified=true,.rf_time_present=true,.rcpi=rcpi,.rsni=40,
        .rcpi_present=true,.rsni_present=true,.compatible_report=true};
    x.current.target=x.observed.target=target;
    return x;
}
static struct obs_ap target_of(unsigned i,unsigned j,bool large)
{
    unsigned ap=large?i/2u:i;
    return g.active.census.aps[(ap+j)%(large?16u:2u)].ap;
}
static struct obs_registered_context lookup(unsigned i,uint64_t now)
{
    struct obs_registered_context ctx;
    assert(obs_lease_gate_evaluation_lookup(&g,OBS_TEST_LEASE_SESSION,g.generation,g.evaluation_generation,
        300u+i,now,&src,&ctx)==OBS_REG_OK);
    return ctx;
}
static void ingest(unsigned clients,unsigned streams,bool large,uint64_t now,uint64_t rf)
{
    static const uint16_t signal[]={60,76,68,64};
    for(unsigned i=0;i<clients;++i) {
        struct obs_registered_context ctx=lookup(i,now);
        for(unsigned j=0;j<streams;++j) {
            struct obs_input x=observation(ctx,target_of(i,j,large),now,rf,signal[j]);
            assert(obs_lease_coord_ingest(&owner,writer(),rf,&x,&src)==OBS_H_OK);
        }
    }
    assert(owner.core.history.used==clients*streams);
}
static void evaluate(unsigned clients,unsigned streams,bool large,uint64_t now,unsigned round)
{
    for(unsigned i=0;i<clients;++i) {
        struct obs_registered_context ctx=lookup(i,now);
        struct obs_inventory inv={.current=ctx.context,.generation=ctx.generation,
            .now_ms=now,.captured_ms=now,.ttl_ms=5000,.scope_id=ctx.scope_id,
            .comparison_domain=11,.complete=true,.count=streams-1};
        for(unsigned j=1;j<streams;++j) {
            struct obs_ap target=target_of(i,j,large);
            inv.rows[j-1]=(struct obs_candidate){.ap=target,.scope_id=ctx.scope_id,.comparison_domain=11,
                .local=OBS_FACT_YES,.capable=OBS_FACT_YES,
                .capacity={.source=OBS_CAP_BOUND_REPLAY,.ap=target,.generation=ctx.generation,
                    .scope_id=ctx.scope_id,.observed_ms=now,.ttl_ms=5000,.associated=large?2u:1u,
                    .admission_limit=16,.busy_permille=200,.count_known=true,.busy_known=true}};
        }
        struct obs_decision dec;
        assert(obs_lease_coord_evaluate(&owner,writer(),&inv,&src,&dec)==OBS_REG_OK);
        assert(dec.delta_x4==32 && dec.candidate_id==target_of(i,1,large).id);
        if(round>=7) assert(dec.status==OBS_DEC_WOULD_CONSIDER && dec.reason==OBS_DEC_R_SUSTAINED &&
            dec.pairs==3 && dec.sustained_ms==now-3000);
        else assert(dec.status==OBS_DEC_OBSERVE && dec.reason==(round<3?OBS_DEC_R_TEMPORAL:OBS_DEC_R_DWELL));
    }
}
static void publish_read(unsigned clients,uint64_t now,unsigned round)
{
    const struct obs_page_request q={.limit_present=true,.limit=clients};
    struct obs_page page;
    assert(obs_lease_coord_publish(&owner,writer(),now,&src)==OBS_SNAP_OK);
    assert(obs_lease_coord_read(&owner,writer(),&q,now,&src,true,&page)==OBS_SNAP_OK);
    assert(page.observation_only && page.count==clients && page.total==clients && !page.more);
    for(unsigned i=0;i<page.count;++i) {
        assert(page.rows[i].delta_x4==32 && page.rows[i].evaluation_ms==now);
        assert(page.rows[i].status==(round>=7?OBS_DEC_WOULD_CONSIDER:OBS_DEC_OBSERVE));
    }
}
int main(int argc,char **argv)
{
    assert(argc==2);
    bool large=!strcmp(argv[1],"max");
    assert(large || !strcmp(argv[1],"small"));
    unsigned clients=large?32u:2u,streams=large?4u:2u;
    if(large) { max_setup(); max_records(301); assert(commit(301)==OBS_REG_CHANGED); }
    else first();
    assert(g.active.census.ap_count==(large?16u:2u) && g.active.census.client_count==clients);
    for(unsigned round=1;round<=127;++round) {
        uint64_t now=(uint64_t)round*1000u;
        uint64_t cpu0=ns(CLOCK_PROCESS_CPUTIME_ID),wall0=ns(CLOCK_MONOTONIC);
        bool renewed=round==5 || round==7 || (round>=9 && round%2==1);
        if(renewed) renew(large,round==5?4201:round==7?6501:now-499);
        uint64_t cpu1=ns(CLOCK_PROCESS_CPUTIME_ID),wall1=ns(CLOCK_MONOTONIC);
        ingest(clients,streams,large,now,round);
        uint64_t cpu2=ns(CLOCK_PROCESS_CPUTIME_ID),wall2=ns(CLOCK_MONOTONIC);
        evaluate(clients,streams,large,now,round);
        uint64_t cpu3=ns(CLOCK_PROCESS_CPUTIME_ID),wall3=ns(CLOCK_MONOTONIC);
        publish_read(clients,now,round);
        uint64_t cpu4=ns(CLOCK_PROCESS_CPUTIME_ID),wall4=ns(CLOCK_MONOTONIC);
        if(round>=8) printf("QUALIFIED ROUND %s %u renew=%u cpu_ns=%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64
            " wall_ns=%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 "\n",argv[1],round,(unsigned)renewed,
            cpu1-cpu0,cpu2-cpu1,cpu3-cpu2,cpu4-cpu3,wall1-wall0,wall2-wall1,wall3-wall2,wall4-wall3);
        if(round==7 || (round>=37 && (round-7)%30==0)) sample(argv[1],round);
    }
    /* Fail closed at exact history capacity or invalid association context,
     * after successful qualified publication. Never mutate internal fields. */
    uint64_t now=127001;
    struct obs_registered_context ctx=lookup(0,now);
    struct obs_input x=observation(ctx,target_of(0,large?4u:0u,large),now,128,60);
    if(!large) { ++x.current.epoch; x.observed.epoch=x.current.epoch; }
    assert(obs_lease_coord_ingest(&owner,writer(),128,&x,&src)==(large?OBS_H_FULL:OBS_H_INVALID));
    cleared();
    struct obs_page page;
    static const struct obs_page empty={0};
    const struct obs_page_request q={0};
    saved=owner;
    assert(obs_lease_coord_read(&owner,writer(),&q,now,&src,true,&page)==OBS_SNAP_UNAVAILABLE);
    assert(!memcmp(&page,&empty,sizeof(page)) && !memcmp(&owner,&saved,sizeof(owner)));
    printf("PASS qualified synthetic %s: %u clients, %u streams, 120 post-dwell rounds, fail-closed negative\n",
        argv[1],clients,clients*streams);
    return 0;
}
