/* SPDX-License-Identifier: GPL-2.0-only */
#include "../observer/registry.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct obs_registry r;
static struct obs_census c;
static struct obs_registered_context out;
static void setup(void)
{
    memset(&r,0,sizeof(r));
    assert(obs_registry_init(&r,1,0)==OBS_REG_OK);
    c=(struct obs_census){.session=1,.generation=1,.now_ms=1000,
        .topology_complete=true,.topology_ms=1000,.topology_id=1,.ap_count=2,.client_count=1,
        .aps={{.ap={5,6,2462},.scope_id=12,.captured_ms=1000,.capture_id=1,.associated=1,
                .settled=true,.complete=true},
              {.ap={7,8,5745},.scope_id=12,.captured_ms=1000,.capture_id=1,
                .settled=true,.complete=true}},
        .clients={{.client=2,.entry_lifetime=3,.epoch=4,.receiver={5,6,2462}}}};
}
static void tick(uint64_t now)
{
    c.generation=r.generation;
    c.now_ms=c.topology_ms=now;
    ++c.topology_id;
    for(unsigned int i=0;i<c.ap_count && i<OBS_REG_AP_MAX;++i) {
        c.aps[i].captured_ms=now;
        ++c.aps[i].capture_id;
    }
}
static enum obs_reg_status lookup(uint64_t now)
{
    return obs_registry_lookup(&r,1,r.generation,2,now,&out);
}
static void stable(void)
{
    static struct obs_registry before;
    struct obs_census_ap tmp;
    setup(); assert(obs_registry_commit(&r,&c)==OBS_REG_CHANGED && r.generation==2);
    assert(lookup(1000)==OBS_REG_OK && out.context.lifecycle==3 &&
        out.context.epoch==4 && out.validity_ms==5000 && out.scope_id==12);
    before=r;
    for(unsigned int i=0;i<1000;++i) assert(lookup(1001)==OBS_REG_OK);
    assert(!memcmp(&r,&before,sizeof(r)));
    tick(2000); tmp=c.aps[0]; c.aps[0]=c.aps[1]; c.aps[1]=tmp;
    assert(obs_registry_commit(&r,&c)==OBS_REG_OK && r.generation==2);
    assert(lookup(6999)==OBS_REG_OK && out.validity_ms==1);
    assert(lookup(7000)==OBS_REG_EXPIRED && !out.context.client);
    tick(7000); assert(obs_registry_commit(&r,&c)==OBS_REG_CHANGED && r.generation==3);
}
static void transitions(void)
{
    setup(); assert(obs_registry_commit(&r,&c)==OBS_REG_CHANGED);
    tick(2000); c.clients[0].entry_lifetime=9;
    assert(obs_registry_commit(&r,&c)==OBS_REG_CHANGED && r.generation==3);
    assert(lookup(2000)==OBS_REG_OK && out.context.lifecycle==9);
    tick(3000); c.clients[0].receiver=c.aps[1].ap;
    c.clients[0].entry_lifetime=10;
    c.aps[0].associated=0; c.aps[1].associated=1; c.clients[0].epoch++;
    assert(obs_registry_commit(&r,&c)==OBS_REG_CHANGED && r.generation==4);
    assert(lookup(3000)==OBS_REG_OK && out.context.receiver.id==7);
    tick(4000); c.client_count=0; c.aps[1].associated=0;
    assert(obs_registry_commit(&r,&c)==OBS_REG_CHANGED);
    assert(lookup(4000)==OBS_REG_NOT_FOUND);
}
static void invalid(void)
{
    setup(); assert(obs_registry_commit(&r,&c)==OBS_REG_CHANGED);
    tick(2000); c.client_count=2;
    c.clients[1]=c.clients[0]; c.clients[1].entry_lifetime=10;
    c.clients[1].receiver=c.aps[1].ap; c.aps[1].associated=1;
    assert(obs_registry_commit(&r,&c)==OBS_REG_INVALID && !r.ready);
    assert(lookup(2000)==OBS_REG_UNAVAILABLE);
    setup(); c.aps[0].associated=2;
    assert(obs_registry_commit(&r,&c)==OBS_REG_INVALID);
    setup(); c.aps[0].settled=false;
    assert(obs_registry_commit(&r,&c)==OBS_REG_INVALID);
    setup(); c.now_ms=3000; c.aps[0].captured_ms=2001; c.aps[1].captured_ms=1000;
    assert(obs_registry_commit(&r,&c)==OBS_REG_INVALID);
    setup(); c.aps[1].ap.id=c.aps[0].ap.id;
    assert(obs_registry_commit(&r,&c)==OBS_REG_INVALID);
    setup(); c.client_count=OBS_REG_CLIENT_MAX+1u;
    assert(obs_registry_commit(&r,&c)==OBS_REG_OVERFLOW);
    setup(); c.ap_count=OBS_REG_AP_MAX+1u;
    assert(obs_registry_commit(&r,&c)==OBS_REG_OVERFLOW);
    setup(); c.topology_complete=false;
    assert(obs_registry_commit(&r,&c)==OBS_REG_OVERFLOW);
}
static void fences(void)
{
    setup(); assert(obs_registry_commit(&r,&c)==OBS_REG_CHANGED);
    assert(obs_registry_invalidate(&r,r.generation,2000)==OBS_REG_CHANGED);
    c.now_ms=2001;
    assert(obs_registry_commit(&r,&c)==OBS_REG_RETRY);
    c.generation=r.generation;
    assert(obs_registry_commit(&r,&c)==OBS_REG_INVALID && !r.ready);
    tick(3000); assert(obs_registry_commit(&r,&c)==OBS_REG_CHANGED);
    assert(lookup(2999)==OBS_REG_CLOCK);
    assert(obs_registry_invalidate(&r,r.generation,2999)==OBS_REG_CLOCK);
    assert(lookup(3000)==OBS_REG_CLOCK);
    setup(); r.generation=UINT64_MAX; c.generation=UINT64_MAX;
    assert(obs_registry_commit(&r,&c)==OBS_REG_OVERFLOW && !r.ready);
    setup(); c.ap_count=c.client_count=0;
    assert(obs_registry_commit(&r,&c)==OBS_REG_CHANGED);
    assert(lookup(5999)==OBS_REG_NOT_FOUND);
    assert(lookup(6000)==OBS_REG_EXPIRED);
}
static void capacity(void)
{
    setup(); c.ap_count=OBS_REG_AP_MAX; c.client_count=OBS_REG_CLIENT_MAX;
    for(unsigned int i=0;i<c.ap_count;++i)
        c.aps[i]=(struct obs_census_ap){.ap={100u+i,1,2462},.scope_id=12,
            .captured_ms=1000,.capture_id=1,.associated=2,.settled=true,.complete=true};
    for(unsigned int i=0;i<c.client_count;++i)
        c.clients[i]=(struct obs_census_client){.client=1u+i,.entry_lifetime=50u+i,
            .epoch=1,.receiver=c.aps[i/2u].ap};
    assert(obs_registry_commit(&r,&c)==OBS_REG_CHANGED);
    for(unsigned int i=0;i<c.client_count;++i)
        assert(obs_registry_lookup(&r,1,r.generation,1u+i,1000,&out)==OBS_REG_OK);
}
static void repeated_census(void)
{
    setup(); assert(obs_registry_commit(&r,&c)==OBS_REG_CHANGED);
    c.generation=r.generation; c.now_ms=1001;
    /* With no new capture, a contradictory row cannot replace the
     * association bound to the already accepted AP observation. */
    c.clients[0].epoch++;
    assert(obs_registry_commit(&r,&c)==OBS_REG_INVALID && !r.ready);
    setup(); c.ap_count=c.client_count=0;
    assert(obs_registry_commit(&r,&c)==OBS_REG_CHANGED);
    c.generation=r.generation; c.now_ms=5999;
    assert(obs_registry_commit(&r,&c)==OBS_REG_OK);
    assert(lookup(6000)==OBS_REG_EXPIRED);
    setup(); assert(obs_registry_commit(&r,&c)==OBS_REG_CHANGED);
    c.generation=r.generation; c.now_ms=1001;
    c.aps[0].captured_ms=1001;
    assert(obs_registry_commit(&r,&c)==OBS_REG_INVALID);
    setup(); assert(obs_registry_commit(&r,&c)==OBS_REG_CHANGED);
    c.generation=r.generation; c.now_ms=1001; c.aps[0].scope_id=13;
    assert(obs_registry_commit(&r,&c)==OBS_REG_INVALID);
    setup(); assert(obs_registry_commit(&r,&c)==OBS_REG_CHANGED);
    tick(2000); c.clients[0].epoch--;
    assert(obs_registry_commit(&r,&c)==OBS_REG_INVALID);
    setup(); assert(obs_registry_commit(&r,&c)==OBS_REG_CHANGED);
    tick(2000); c.clients[0].client=20;
    assert(obs_registry_commit(&r,&c)==OBS_REG_INVALID);
    setup(); assert(obs_registry_commit(&r,&c)==OBS_REG_CHANGED);
    c.generation=r.generation; c.now_ms=1001;
    assert(obs_registry_commit(&r,&c)==OBS_REG_OK);
    assert(lookup(5999)==OBS_REG_OK && out.validity_ms==1);
    assert(lookup(6000)==OBS_REG_EXPIRED);
}

int main(void)
{
    stable(); puts("PASS stable census, order independence, read isolation and expiry gap reset");
    transitions(); puts("PASS entry recreation, association move and disappearance generations");
    invalid(); puts("PASS ambiguous/incomplete census, counts, skew and bounds fail closed");
    fences(); puts("PASS invalidation fence, stale writer, clock, exhaustion and empty expiry");
    capacity(); puts("PASS 16 APs and 32 clients complete bounded census");
    repeated_census(); puts("PASS contradictory repeated capture and empty topology cannot renew freshness");
    printf("registry_bytes=%zu census_bytes=%zu context_bytes=%zu\n",sizeof(r),sizeof(c),sizeof(out));
    return 0;
}
