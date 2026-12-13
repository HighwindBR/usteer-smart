/* SPDX-License-Identifier: GPL-2.0-only */
#include "../observer/assembly.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static struct obs_discovery d;
static struct obs_completed_pool p;
static struct obs_closed_scope s;
static struct obs_census out;
static void setup(unsigned int aps)
{
    memset(&d,0,sizeof(d)); memset(&p,0,sizeof(p)); memset(&s,0,sizeof(s));
    s.session=71; s.config=3; s.gap=4; s.revision=6;
    s.topology_id=1; s.topology_ms=100; s.count=aps;
    s.authoritative=true; s.continuous=true;
    assert(obs_discovery_begin(&d,71,3,100,true));
    for(unsigned int i=0;i<aps;++i) {
        s.members[i].fence=(struct obs_completed_fence){71,i+1,i+100,3,4,6,i+10,2462};
        s.members[i].scope_id=42;
        assert(obs_discovery_note(&d,i+10)); assert(obs_discovery_bind(&d,i+10,i+1));
    }
    assert(obs_discovery_finish(&d,71,3,110,true,aps));
}
static void record(unsigned int ap,unsigned int n,uint64_t time,uint64_t base,uint64_t ticket)
{
    struct obs_completed_fence f=s.members[ap].fence;
    struct obs_req_stage req={.binding={.session=f.session,.ap=f.ap,.context=f.context,
        .config=f.config,.gap=f.gap,.peer=f.peer,.seq=1},
        .ticket=ticket,.issued_ms=time-1,.captured_ms=time,.revision=f.revision,
        .count=n,.seen=true,.staged=true};
    struct obs_life_entry rows[OBS_COMPLETED_ROWS];
    assert(n<=OBS_COMPLETED_ROWS);
    for(unsigned int i=0;i<n;++i) {
        req.ids[i]=base+i+1000;
        rows[i]=(struct obs_life_entry){.id=req.ids[i],.ap=f.ap,.client=base+i,.epoch=base+i+2000};
    }
    assert(obs_completed_record(&p,&req,f,time+1,rows));
}
static void check(enum obs_assembly_status expected,uint64_t now)
{
    memset(&out,0xa5,sizeof(out));
    assert(obs_assemble(&d,&p,&s,1,now,&out)==expected);
    if(expected!=OBS_ASSEMBLY_OK) {
        const unsigned char *bytes=(const unsigned char *)&out;
        for(size_t i=0;i<sizeof(out);++i) assert(!bytes[i]);
    }
}
int main(void)
{
    setup(2); record(0,1,200,10,1); record(1,1,1200,20,2);
    check(OBS_ASSEMBLY_OK,1201);
    assert(out.ap_count==2 && out.client_count==2 && out.topology_complete &&
        out.topology_ms==100 && out.topology_id==1 && out.aps[0].captured_ms==200 &&
        out.aps[1].captured_ms==1200 && out.aps[0].capture_id==1 && out.aps[1].capture_id==2);
    struct obs_registry reg={0};
    assert(obs_registry_init(&reg,71,100)==OBS_REG_OK);
    assert(obs_registry_commit(&reg,&out)==OBS_REG_CHANGED);
    struct obs_registered_context ctx;
    assert(obs_registry_lookup(&reg,71,reg.generation,10,1201,&ctx)==OBS_REG_OK);
    assert(ctx.validity_ms==3899);
    struct obs_census before=out;
    check(OBS_ASSEMBLY_OK,5099);
    before.now_ms=5099;
    assert(!memcmp(&out,&before,sizeof(out)));
    check(OBS_ASSEMBLY_STALE,5100);
    puts("PASS assembly original topology/AP times, exact skew and TTL, Registry compatibility without read refresh");
    setup(2); record(0,1,200,10,1); record(1,1,201,20,2);
    s.authoritative=false; check(OBS_ASSEMBLY_SCOPE,202); s.authoritative=true;
    s.continuous=false; check(OBS_ASSEMBLY_SCOPE,202); s.continuous=true;
    s.count=1; check(OBS_ASSEMBLY_SCOPE,202); s.count=2;
    s.members[1].fence.peer=99; check(OBS_ASSEMBLY_SCOPE,202); s.members[1].fence.peer=11;
    s.members[1].fence.frequency=1; check(OBS_ASSEMBLY_SCOPE,202); s.members[1].fence.frequency=2462;
    s.members[1]=s.members[0]; check(OBS_ASSEMBLY_AMBIGUOUS,202);
    puts("PASS assembly no inferred scope, exact membership, unsupported frequency, duplicate AP refusal");
    setup(2); record(0,1,200,10,1);
    check(OBS_ASSEMBLY_CAPTURE,201);
    record(1,1,1201,20,2); check(OBS_ASSEMBLY_SKEW,1202);
    setup(2); record(0,1,200,10,1); record(1,1,201,20,2);
    ++s.revision; ++s.members[0].fence.revision; ++s.members[1].fence.revision;
    check(OBS_ASSEMBLY_CAPTURE,202);
    --s.revision; --s.members[0].fence.revision; --s.members[1].fence.revision;
    obs_completed_drop(&p,2); check(OBS_ASSEMBLY_CAPTURE,202);
    puts("PASS assembly missing/pending capture, skew overflow and current revision fences");
    setup(2); record(0,1,200,10,1); record(1,1,201,10,2);
    check(OBS_ASSEMBLY_AMBIGUOUS,202);
    setup(2); record(0,32,200,10,1); record(1,1,201,100,2);
    check(OBS_ASSEMBLY_OVERFLOW,202);
    setup(16);
    for(unsigned int i=0;i<16;++i) record(i,2,200+i,10+2*i,i+1);
    check(OBS_ASSEMBLY_OK,216);
    assert(out.ap_count==16 && out.client_count==32);
    s.count=17; check(OBS_ASSEMBLY_OVERFLOW,216);
    puts("PASS assembly global duplicate client refusal, 33-client overflow, exact 16 AP/32 client capacity");
    setup(0); check(OBS_ASSEMBLY_OK,110);
    assert(!out.ap_count && !out.client_count && out.topology_complete);
    check(OBS_ASSEMBLY_STALE,5100);
    setup(1); record(0,0,200,10,1); check(OBS_ASSEMBLY_OK,201);
    assert(out.ap_count==1 && !out.client_count);
    obs_discovery_invalidate(&d); check(OBS_ASSEMBLY_STALE,201);
    printf("PASS assembly explicit empty scope only, empty AP, invalidation; scope bytes=%zu census bytes=%zu\n",sizeof(s),sizeof(out));
    return 0;
}
