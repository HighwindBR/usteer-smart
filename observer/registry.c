/* SPDX-License-Identifier: GPL-2.0-only */
#include "registry.h"
#include <string.h>

typedef char reg_budget_check[
    sizeof(struct obs_registry)+sizeof(struct obs_census)<=OBS_REG_BUDGET?1:-1];
typedef char total_budget_check[
    sizeof(struct obs_history)+OBS_HISTORY_SLOTS*sizeof(struct obs_decision_state)+
    sizeof(struct obs_snapshot_store)+sizeof(struct obs_inventory)+
    sizeof(struct obs_comparison)+sizeof(struct obs_decision)+
    sizeof(struct obs_publish)+sizeof(struct obs_page)+
    sizeof(struct obs_registry)+sizeof(struct obs_census)<=256u*1024u?1:-1];

static bool same_ap(struct obs_ap a,struct obs_ap b)
{
    return a.id==b.id && a.generation==b.generation && a.frequency_mhz==b.frequency_mhz;
}
static bool ap_valid(struct obs_ap a)
{
    return a.id && a.generation && obs_frequency_supported(a.frequency_mhz);
}
static bool same_client(const struct obs_census_client *a,const struct obs_census_client *b)
{
    return a->client==b->client && a->entry_lifetime==b->entry_lifetime &&
        a->epoch==b->epoch && same_ap(a->receiver,b->receiver);
}
static const struct obs_census_ap *find_ap(const struct obs_census *c,struct obs_ap a)
{
    for(unsigned int i=0;i<c->ap_count;++i)
        if(same_ap(c->aps[i].ap,a))
            return &c->aps[i];
    return 0;
}
static const struct obs_census_client *find_client(const struct obs_census *c,uint64_t id)
{
    for(unsigned int i=0;i<c->client_count;++i)
        if(c->clients[i].client==id)
            return &c->clients[i];
    return 0;
}
static uint64_t remaining(const struct obs_census *c,uint64_t now)
{
    uint64_t ttl=OBS_REG_TTL_MS;
    for(unsigned int i=0;i<c->ap_count;++i) {
        uint64_t then=c->aps[i].captured_ms;
        if(now<then || now-then>=OBS_REG_TTL_MS)
            return 0;
        if(OBS_REG_TTL_MS-(now-then)<ttl)
            ttl=OBS_REG_TTL_MS-(now-then);
    }
    /* Empty topology still has bounded freshness; do not let zero rows
     * describe a network forever. */
    if(now<c->topology_ms || now-c->topology_ms>=OBS_REG_TTL_MS)
        return 0;
    if(OBS_REG_TTL_MS-(now-c->topology_ms)<ttl)
        ttl=OBS_REG_TTL_MS-(now-c->topology_ms);
    return ttl;
}
static bool advance(struct obs_registry *r)
{
    if(r->generation==UINT64_MAX) {
        r->blocked=true;
        r->ready=false;
        memset(&r->active,0,sizeof(r->active));
        return false;
    }
    ++r->generation;
    return true;
}
static enum obs_reg_status revoke(struct obs_registry *r,uint64_t now,
                                  enum obs_reg_status reason)
{
    r->ready=false;
    r->floor_ms=now;
    memset(&r->active,0,sizeof(r->active));
    return advance(r)?reason:OBS_REG_OVERFLOW;
}
static enum obs_reg_status writer(struct obs_registry *r,uint64_t generation,uint64_t now)
{
    if(!r || !r->session || !generation)
        return OBS_REG_INVALID;
    if(r->blocked)
        return OBS_REG_CLOCK;
    if(generation!=r->generation)
        return OBS_REG_RETRY;
    if(now<r->last_now) {
        r->ready=false; r->blocked=true;
        memset(&r->active,0,sizeof(r->active));
        return OBS_REG_CLOCK;
    }
    r->last_now=now;
    return OBS_REG_OK;
}
enum obs_reg_status obs_registry_init(struct obs_registry *r,uint64_t session,uint64_t now)
{
    if(!r || !session || r->session)
        return OBS_REG_INVALID;
    memset(r,0,sizeof(*r));
    r->session=session; r->generation=1; r->last_now=r->floor_ms=now;
    return OBS_REG_OK;
}
enum obs_reg_status obs_registry_invalidate(struct obs_registry *r,uint64_t generation,uint64_t now)
{
    enum obs_reg_status rc=writer(r,generation,now);
    return rc==OBS_REG_OK?revoke(r,now,OBS_REG_CHANGED):rc;
}
static const struct obs_census_ap *find_ap_id(const struct obs_census *c,uint64_t id)
{
    for(unsigned int i=0;i<c->ap_count;++i)
        if(c->aps[i].ap.id==id)
            return &c->aps[i];
    return 0;
}
static bool same_topology(const struct obs_census *a,const struct obs_census *b)
{
    if(a->ap_count!=b->ap_count)
        return false;
    for(unsigned int i=0;i<a->ap_count;++i) {
        const struct obs_census_ap *x=&a->aps[i],*y=find_ap(b,x->ap);
        if(!y || x->scope_id!=y->scope_id)
            return false;
    }
    return true;
}
static bool same_ap_clients(const struct obs_census *a,const struct obs_census *b,
                           struct obs_ap ap)
{
    for(unsigned int i=0;i<a->client_count;++i) {
        const struct obs_census_client *x=&a->clients[i],*y;
        if(!same_ap(x->receiver,ap)) continue;
        y=find_client(b,x->client);
        if(!y || !same_client(x,y)) return false;
    }
    return true;
}
static bool census_valid(const struct obs_registry *r,const struct obs_census *c)
{
    unsigned int counts[OBS_REG_AP_MAX]={0};
    uint64_t min=c->now_ms,max=0;
    if(!c->topology_id || c->topology_ms<r->floor_ms ||
        c->topology_ms>c->now_ms || c->now_ms-c->topology_ms>=OBS_REG_TTL_MS)
        return false;
    if(r->ready && (c->topology_id<r->active.topology_id ||
        c->topology_ms<r->active.topology_ms ||
        (c->topology_id==r->active.topology_id &&
         (c->topology_ms!=r->active.topology_ms || !same_topology(&r->active,c)))))
        return false;
    for(unsigned int i=0;i<c->ap_count;++i) {
        const struct obs_census_ap *a=&c->aps[i];
        if(!ap_valid(a->ap) || !a->scope_id || !a->capture_id || !a->complete || !a->settled ||
            a->associated>OBS_REG_CLIENT_MAX || a->captured_ms<r->floor_ms ||
            a->captured_ms>c->now_ms || c->now_ms-a->captured_ms>=OBS_REG_TTL_MS)
            return false;
        for(unsigned int j=0;j<i;++j)
            if(c->aps[j].ap.id==a->ap.id)
                return false;
        if(a->captured_ms<min) min=a->captured_ms;
        if(a->captured_ms>max) max=a->captured_ms;
        if(r->ready) {
            const struct obs_census_ap *old=find_ap_id(&r->active,a->ap.id);
            if(old && (a->capture_id<old->capture_id ||
                a->captured_ms<old->captured_ms ||
                a->ap.generation<old->ap.generation ||
                (a->capture_id==old->capture_id &&
                 (!same_ap(a->ap,old->ap) || a->scope_id!=old->scope_id ||
                  a->captured_ms!=old->captured_ms || a->associated!=old->associated ||
                  !same_ap_clients(&r->active,c,a->ap)))))
                return false;
        }
    }
    if(c->ap_count && max-min>OBS_REG_SKEW_MS)
        return false;
    for(unsigned int i=0;i<c->client_count;++i) {
        const struct obs_census_client *cl=&c->clients[i];
        unsigned int ap;
        if(!cl->client || !cl->entry_lifetime || !cl->epoch)
            return false;
        if(r->ready) {
            for(unsigned int j=0;j<r->active.client_count;++j) {
                const struct obs_census_client *old=&r->active.clients[j];
                if(old->entry_lifetime==cl->entry_lifetime &&
                    (old->client!=cl->client || old->receiver.id!=cl->receiver.id ||
                     old->epoch>cl->epoch))
                    return false;
            }
        }
        for(unsigned int j=0;j<i;++j)
            if(c->clients[j].client==cl->client ||
                c->clients[j].entry_lifetime==cl->entry_lifetime)
                return false;
        for(ap=0;ap<c->ap_count;++ap)
            if(same_ap(c->aps[ap].ap,cl->receiver))
                break;
        if(ap==c->ap_count)
            return false;
        ++counts[ap];
    }
    for(unsigned int i=0;i<c->ap_count;++i)
        if(counts[i]!=c->aps[i].associated)
            return false;
    return true;
}
static bool same_census(const struct obs_census *a,const struct obs_census *b)
{
    if(a->ap_count!=b->ap_count || a->client_count!=b->client_count)
        return false;
    for(unsigned int i=0;i<a->ap_count;++i) {
        const struct obs_census_ap *x=&a->aps[i],*y=find_ap(b,x->ap);
        if(!y || x->scope_id!=y->scope_id || x->associated!=y->associated)
            return false;
    }
    for(unsigned int i=0;i<a->client_count;++i) {
        const struct obs_census_client *x=&a->clients[i],*y=find_client(b,x->client);
        if(!y || !same_client(x,y))
            return false;
    }
    return true;
}
enum obs_reg_status obs_registry_commit(struct obs_registry *r,const struct obs_census *c)
{
    enum obs_reg_status rc;
    bool changed;
    if(!r || !c || c->session!=r->session)
        return OBS_REG_INVALID;
    rc=writer(r,c->generation,c->now_ms);
    if(rc!=OBS_REG_OK)
        return rc;
    if(!c->topology_complete || c->ap_count>OBS_REG_AP_MAX ||
        c->client_count>OBS_REG_CLIENT_MAX)
        return revoke(r,c->now_ms,OBS_REG_OVERFLOW);
    if(!census_valid(r,c))
        return revoke(r,c->now_ms,OBS_REG_INVALID);
    changed=!r->ready || !remaining(&r->active,c->now_ms) || !same_census(&r->active,c);
    if(changed && !advance(r))
        return OBS_REG_OVERFLOW;
    /* Copy only bounded used rows; no uninitialized tail retention. */
    memset(&r->active,0,sizeof(r->active));
    r->active.session=r->session; r->active.generation=r->generation;
    r->active.now_ms=c->now_ms; r->active.topology_complete=true;
    r->active.topology_id=c->topology_id; r->active.topology_ms=c->topology_ms;
    r->active.ap_count=c->ap_count; r->active.client_count=c->client_count;
    for(unsigned int i=0;i<c->ap_count;++i) r->active.aps[i]=c->aps[i];
    for(unsigned int i=0;i<c->client_count;++i) r->active.clients[i]=c->clients[i];
    r->ready=true;
    return changed?OBS_REG_CHANGED:OBS_REG_OK;
}
enum obs_reg_status obs_registry_check(const struct obs_registry *r,uint64_t session,
    uint64_t generation,uint64_t now,uint64_t *validity_ms)
{
    if(!validity_ms) return OBS_REG_INVALID;
    *validity_ms=0;
    if(!r || !session || !generation) return OBS_REG_INVALID;
    if(session!=r->session || generation!=r->generation) return OBS_REG_RETRY;
    if(r->blocked || now<r->last_now) return OBS_REG_CLOCK;
    if(!r->ready) return OBS_REG_UNAVAILABLE;
    *validity_ms=remaining(&r->active,now);
    return *validity_ms?OBS_REG_OK:OBS_REG_EXPIRED;
}
enum obs_reg_status obs_registry_lookup(const struct obs_registry *r,uint64_t session,
    uint64_t generation,uint64_t client,uint64_t now,struct obs_registered_context *out)
{
    const struct obs_census_client *cl;
    const struct obs_census_ap *ap;
    uint64_t ttl;
    if(!out) return OBS_REG_INVALID;
    memset(out,0,sizeof(*out));
    if(!client) return OBS_REG_INVALID;
    enum obs_reg_status rc=obs_registry_check(r,session,generation,now,&ttl);
    if(rc!=OBS_REG_OK) return rc;
    cl=find_client(&r->active,client);
    if(!cl) return OBS_REG_NOT_FOUND;
    ap=find_ap(&r->active,cl->receiver);
    if(!ap) return OBS_REG_INVALID;
    out->context=(struct obs_context){.session=session,.client=client,
        .lifecycle=cl->entry_lifetime,.epoch=cl->epoch,.receiver=cl->receiver,
        .target=cl->receiver,.settled=true,.associated=true,.local_scope=true};
    out->generation=generation; out->scope_id=ap->scope_id; out->validity_ms=ttl;
    return OBS_REG_OK;
}
