/* SPDX-License-Identifier: GPL-2.0-only */
#include "assembly.h"
#include "continuity.h"
#include <string.h>
typedef char assembly_budget_check[
    sizeof(struct obs_closed_scope)+sizeof(struct obs_discovery)+
    sizeof(struct obs_completed_ap)+sizeof(struct obs_census)<=16u*1024u?1:-1];

static enum obs_assembly_status fail(struct obs_census *out, enum obs_assembly_status st)
{
    memset(out,0,sizeof(*out));
    return st;
}
static enum obs_assembly_status assemble_rows(const struct obs_discovery *original,
    const struct obs_completed_pool *pool, const struct obs_closed_scope *scope,
    uint64_t registry_generation, uint64_t now, struct obs_census *out)
{
    const struct obs_discovery d=*original;
    struct obs_completed_ap c;
    uint64_t earliest=now, latest=0;
    if(!out) return OBS_ASSEMBLY_INVALID;
    memset(out,0,sizeof(*out));
    if(!pool || !scope || !registry_generation || !now)
        return OBS_ASSEMBLY_INVALID;
    if(!scope->authoritative || !scope->continuous || !scope->session ||
        !scope->gap || !scope->revision || !scope->topology_id || !scope->topology_ms)
        return OBS_ASSEMBLY_SCOPE;
    if(scope->count>OBS_REG_AP_MAX || d.count>OBS_REG_AP_MAX)
        return OBS_ASSEMBLY_OVERFLOW;
    if(d.serial!=scope->topology_id || d.captured_ms!=scope->topology_ms ||
        d.count!=scope->count || d.completed_ms<d.captured_ms)
        return OBS_ASSEMBLY_SCOPE;
    /* Validate exact bijection between expected configured and discovered
     * membership. Do not infer expected scope from the successful subset. */
    for(unsigned int i=0;i<scope->count;++i) {
        const struct obs_scope_member *m=&scope->members[i];
        struct obs_completed_fence f=m->fence;
        unsigned int matches=0;
        if(!m->scope_id || !f.ap || !f.peer || !f.context ||
            f.context==UINT64_MAX || f.session!=scope->session ||
            f.config!=scope->config || f.gap!=scope->gap ||
            f.revision!=scope->revision || f.frequency<=0 ||
            !obs_frequency_supported((unsigned int)f.frequency))
            return fail(out,OBS_ASSEMBLY_SCOPE);
        for(unsigned int j=0;j<i;++j)
            if(scope->members[j].fence.ap==f.ap || scope->members[j].fence.peer==f.peer)
                return fail(out,OBS_ASSEMBLY_AMBIGUOUS);
        for(unsigned int j=0;j<d.count;++j)
            if(d.members[j].ap==f.ap && d.members[j].peer==f.peer)
                ++matches;
        if(matches!=1) return fail(out,OBS_ASSEMBLY_SCOPE);
        if(!obs_completed_read(pool,f,now,&c))
            return fail(out,OBS_ASSEMBLY_CAPTURE);
        if(!c.capture_id || !c.request_ticket || !c.captured_ms ||
            c.captured_ms<d.captured_ms || c.completed_ms<c.captured_ms ||
            now<c.completed_ms || now-c.captured_ms>=OBS_REG_TTL_MS)
            return fail(out,OBS_ASSEMBLY_STALE);
        if(c.count>OBS_COMPLETED_ROWS || c.count>OBS_REG_CLIENT_MAX-out->client_count)
            return fail(out,OBS_ASSEMBLY_OVERFLOW);
        for(unsigned int j=0;j<i;++j)
            if(out->aps[j].capture_id==c.capture_id)
                return fail(out,OBS_ASSEMBLY_AMBIGUOUS);
        if(c.captured_ms<earliest) earliest=c.captured_ms;
        if(c.captured_ms>latest) latest=c.captured_ms;
        if(latest-earliest>OBS_REG_SKEW_MS)
            return fail(out,OBS_ASSEMBLY_SKEW);
        struct obs_ap ap={.id=f.ap,.generation=f.context,.frequency_mhz=(uint32_t)f.frequency};
        out->aps[i]=(struct obs_census_ap){.ap=ap,.scope_id=m->scope_id,
            .captured_ms=c.captured_ms,.capture_id=c.capture_id,.associated=c.count,
            .settled=true,.complete=true};
        for(unsigned int j=0;j<c.count;++j) {
            struct obs_completed_row row=c.rows[j];
            if(!row.client || !row.entry || !row.epoch)
                return fail(out,OBS_ASSEMBLY_INVALID);
            for(unsigned int k=0;k<out->client_count;++k)
                if(out->clients[k].client==row.client || out->clients[k].entry_lifetime==row.entry)
                    return fail(out,OBS_ASSEMBLY_AMBIGUOUS);
            out->clients[out->client_count++]=(struct obs_census_client){
                .client=row.client,.entry_lifetime=row.entry,.epoch=row.epoch,.receiver=ap};
        }
    }
    out->session=scope->session; out->generation=registry_generation; out->now_ms=now;
    out->topology_id=d.serial; out->topology_ms=d.captured_ms;
    out->ap_count=scope->count; out->topology_complete=true;
    return OBS_ASSEMBLY_OK;
}

enum obs_assembly_status obs_assemble(const struct obs_discovery *discovery,
    const struct obs_completed_pool *pool, const struct obs_closed_scope *scope,
    uint64_t registry_generation,uint64_t now,struct obs_census *out)
{
    struct obs_discovery original;
    if(!out) return OBS_ASSEMBLY_INVALID;
    memset(out,0,sizeof(*out));
    if(!discovery || !pool || !scope || !registry_generation || !now)
        return OBS_ASSEMBLY_INVALID;
    if(!scope->authoritative || !scope->continuous || !scope->session ||
        !scope->gap || !scope->revision || !scope->topology_id || !scope->topology_ms)
        return OBS_ASSEMBLY_SCOPE;
    if(scope->count>OBS_REG_AP_MAX || discovery->count>OBS_REG_AP_MAX)
        return OBS_ASSEMBLY_OVERFLOW;
    if(!obs_discovery_read(discovery,scope->session,scope->config,now,&original))
        return OBS_ASSEMBLY_STALE;
    return assemble_rows(&original,pool,scope,registry_generation,now,out);
}
enum obs_assembly_status obs_assemble_leased(const struct obs_continuity *state,
    const struct obs_discovery *discovery,const struct obs_completed_pool *pool,
    const struct obs_closed_scope *scope,uint64_t scope_token,
    uint64_t registry_generation,uint64_t now,struct obs_leased_census *out)
{
    if(!out) return OBS_ASSEMBLY_INVALID;
    memset(out,0,sizeof(*out));
    if(!state || !discovery || !pool || !scope || !registry_generation || !now)
        return OBS_ASSEMBLY_INVALID;
    if(!obs_continuity_read(state,discovery,pool,scope,scope_token,now,&out->proof))
        return OBS_ASSEMBLY_STALE;
    enum obs_assembly_status rc=assemble_rows(discovery,pool,scope,registry_generation,now,&out->census);
    if(rc!=OBS_ASSEMBLY_OK)
        memset(out,0,sizeof(*out));
    return rc;
}
