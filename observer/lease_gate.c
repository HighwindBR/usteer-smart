/* SPDX-License-Identifier: GPL-2.0-only */
#include "lease_gate.h"
#include <string.h>
typedef char lease_gate_budget[sizeof(struct obs_lease_gate)<=8192u?1:-1];

static bool same_ap(struct obs_ap a,struct obs_ap b)
{
    return a.id==b.id && a.generation==b.generation && a.frequency_mhz==b.frequency_mhz;
}
static bool same_authority(const struct obs_continuity_authority *a,
    const struct obs_continuity_authority *b)
{
    if(!a->verified || !a->event_continuity || !b->verified || !b->event_continuity ||
       a->session!=b->session || a->config!=b->config || a->gap!=b->gap ||
       a->scope_token!=b->scope_token || !a->count || a->count>OBS_REG_AP_MAX ||
       a->count!=b->count) return false;
    for(unsigned int i=0;i<a->count;++i)
        if(a->members[i].ap!=b->members[i].ap || a->members[i].peer!=b->members[i].peer ||
           a->members[i].scope_id!=b->members[i].scope_id) return false;
    return true;
}
static bool same_proof(const struct obs_continuity_record *a,
    const struct obs_continuity_record *b)
{
    if(a->session!=b->session || a->config!=b->config || a->gap!=b->gap ||
       a->revision!=b->revision || a->scope_token!=b->scope_token ||
       a->discovery_id!=b->discovery_id || a->discovery_ms!=b->discovery_ms ||
       a->lease_id!=b->lease_id || a->validated_ms!=b->validated_ms ||
       a->completed_ms!=b->completed_ms || a->count!=b->count ||
       a->count>OBS_REG_AP_MAX) return false;
    for(unsigned int i=0;i<a->count;++i)
        if(a->capture_ids[i]!=b->capture_ids[i] || a->capture_ms[i]!=b->capture_ms[i]) return false;
    return true;
}
static bool same_census(const struct obs_census *a,const struct obs_census *b)
{
    /* Assembly uses the pinned canonical AP order and original row order.
     * Compare fields, not struct padding or the current assembly clock. */
    if(a->session!=b->session || a->generation!=b->generation ||
       a->topology_id!=b->topology_id || a->topology_ms!=b->topology_ms ||
       !a->topology_complete || !b->topology_complete ||
       a->ap_count!=b->ap_count || a->client_count!=b->client_count ||
       a->ap_count>OBS_REG_AP_MAX || a->client_count>OBS_REG_CLIENT_MAX) return false;
    for(unsigned int i=0;i<a->ap_count;++i) {
        const struct obs_census_ap *x=&a->aps[i],*y=&b->aps[i];
        if(!same_ap(x->ap,y->ap) || x->scope_id!=y->scope_id ||
           x->captured_ms!=y->captured_ms || x->capture_id!=y->capture_id ||
           x->associated!=y->associated || !x->settled || !y->settled ||
           !x->complete || !y->complete) return false;
    }
    for(unsigned int i=0;i<a->client_count;++i) {
        const struct obs_census_client *x=&a->clients[i],*y=&b->clients[i];
        if(x->client!=y->client || x->entry_lifetime!=y->entry_lifetime ||
           x->epoch!=y->epoch || !same_ap(x->receiver,y->receiver)) return false;
    }
    return true;
}
static enum obs_reg_status stop(struct obs_lease_gate *g,enum obs_reg_status reason)
{
    g->ready=false; g->stopped=true; g->terminal=reason;
    memset(&g->active,0,sizeof(g->active));
    return reason;
}
static bool advance(struct obs_lease_gate *g,uint64_t now,bool reset_evaluation)
{
    if(g->generation==UINT64_MAX ||
       (reset_evaluation && g->evaluation_generation==UINT64_MAX)) {
        (void)stop(g,OBS_REG_OVERFLOW);
        return false;
    }
    ++g->generation;
    if(reset_evaluation) {
        ++g->evaluation_generation;
        g->evaluation_floor_ms=now;
    }
    return true;
}
static enum obs_reg_status revoke(struct obs_lease_gate *g,uint64_t now,enum obs_reg_status reason)
{
    if(!g->ready) return reason;
    g->ready=false; g->floor_ms=now;
    memset(&g->active,0,sizeof(g->active));
    return advance(g,now,true)?reason:OBS_REG_OVERFLOW;
}
static enum obs_reg_status identity(const struct obs_lease_gate *g,uint64_t session,
    uint64_t generation,uint64_t now)
{
    if(!g || !g->generation || !session || !generation) return OBS_REG_INVALID;
    if(session!=g->authority.session || generation!=g->generation) return OBS_REG_RETRY;
    if(g->stopped) return g->terminal;
    if(now<g->last_now) return OBS_REG_CLOCK;
    return OBS_REG_OK;
}
static enum obs_reg_status writer(struct obs_lease_gate *g,uint64_t session,
    uint64_t generation,uint64_t now)
{
    enum obs_reg_status rc=identity(g,session,generation,now);
    if(rc==OBS_REG_CLOCK && g && !g->stopped) return stop(g,rc);
    if(rc==OBS_REG_OK) g->last_now=now;
    return rc;
}
enum obs_reg_status obs_lease_gate_init(struct obs_lease_gate *g,
    const struct obs_continuity *s,const struct obs_discovery *d,uint64_t now)
{
    if(!g || g->generation || !s || !d || !s->bound || s->blocked ||
       now<s->last_ms) return OBS_REG_INVALID;
    /* Revalidate the original independent authority without retaining
     * the temporary bind, minting a lease, or touching the producer. */
    struct obs_continuity check={0};
    if(!obs_continuity_bind(&check,&s->authority,d,now) ||
       s->active.discovery_id!=d->serial || s->active.discovery_ms!=d->captured_ms)
        return OBS_REG_INVALID;
    memset(g,0,sizeof(*g));
    g->authority=s->authority;
    g->discovery_id=d->serial; g->discovery_ms=d->captured_ms;
    g->discovery_completed_ms=d->completed_ms;
    g->generation=g->evaluation_generation=1;
    g->last_now=g->floor_ms=g->evaluation_floor_ms=now;
    return OBS_REG_OK;
}
/* Independently cross-check the redundant proof fields against pinned
 * identity, current producer state, and exact assembled capture rows.
 * The continuity producer is trusted, but a contradictory envelope
 * is not a valid consumer input. No synthesized timestamp. */
static bool envelope_valid(const struct obs_lease_gate *g,
    const struct obs_lease_sources *src,uint64_t now,const struct obs_leased_census *x)
{
    const struct obs_continuity_record *p=&x->proof;
    const struct obs_census *c=&x->census;
    if(p->session!=g->authority.session || p->config!=g->authority.config ||
       p->gap!=g->authority.gap || p->scope_token!=g->authority.scope_token ||
       p->discovery_id!=g->discovery_id || p->discovery_ms!=g->discovery_ms ||
       p->revision!=src->scope->revision || !p->lease_id ||
       p->lease_id!=src->state->serial || !p->count || p->count!=g->authority.count ||
       p->count>OBS_REG_AP_MAX || c->ap_count!=p->count ||
       c->session!=p->session || c->topology_id!=p->discovery_id ||
       c->topology_ms!=p->discovery_ms || c->generation!=g->generation ||
       c->now_ms!=now || !c->topology_complete ||
       p->completed_ms>src->state->last_ms || p->completed_ms>now)
        return false;
    uint64_t earliest=now,latest_terminal=0;
    for(unsigned int i=0;i<p->count;++i) {
        const struct obs_census_ap *ap=&c->aps[i];
        struct obs_completed_ap original;
        if(ap->ap.id!=g->authority.members[i].ap ||
           ap->scope_id!=g->authority.members[i].scope_id ||
           ap->capture_id!=p->capture_ids[i] ||
           ap->captured_ms!=p->capture_ms[i] ||
           !p->capture_ids[i] || p->capture_ids[i]>src->pool->serial ||
           !obs_completed_read(src->pool,src->scope->members[i].fence,now,&original))
            return false;
        if(original.capture_id!=ap->capture_id || original.captured_ms!=ap->captured_ms)
            return false;
        if(ap->captured_ms<earliest) earliest=ap->captured_ms;
        if(original.completed_ms>latest_terminal) latest_terminal=original.completed_ms;
    }
    return p->validated_ms==earliest && p->completed_ms==latest_terminal &&
        p->completed_ms>=p->validated_ms;
}
static enum obs_reg_status assemble(const struct obs_lease_gate *g,
    const struct obs_lease_sources *src,uint64_t now,struct obs_leased_census *out)
{
    if(!src || !src->state || !src->discovery || !src->pool || !src->scope)
        return OBS_REG_UNAVAILABLE;
    const struct obs_continuity *s=src->state;
    const struct obs_discovery *d=src->discovery;
    const struct obs_closed_scope *c=src->scope;
    if(s->blocked || !s->bound || !same_authority(&g->authority,&s->authority) ||
       !d->valid || d->active || d->bad || d->blocked ||
       d->session!=g->authority.session || d->config!=g->authority.config ||
       d->serial!=g->discovery_id || d->captured_ms!=g->discovery_ms ||
       d->completed_ms!=g->discovery_completed_ms ||
       !c->authoritative || !c->continuous || c->session!=g->authority.session ||
       c->config!=g->authority.config || c->gap!=g->authority.gap ||
       c->topology_id!=g->discovery_id || c->topology_ms!=g->discovery_ms ||
       c->count!=g->authority.count) return OBS_REG_INVALID;
    for(unsigned int i=0;i<c->count;++i)
        if(c->members[i].fence.ap!=g->authority.members[i].ap ||
           c->members[i].fence.peer!=g->authority.members[i].peer ||
           c->members[i].scope_id!=g->authority.members[i].scope_id)
            return OBS_REG_INVALID;
    if(src->pool->blocked) return OBS_REG_INVALID;
    if(now<s->last_ms || now<src->pool->last_ms) return OBS_REG_CLOCK;
    if(s->ready && now>=s->active.validated_ms &&
       now-s->active.validated_ms>=OBS_REG_TTL_MS) return OBS_REG_EXPIRED;
    enum obs_assembly_status rc=obs_assemble_leased(s,d,src->pool,c,
        g->authority.scope_token,g->generation,now,out);
    if(rc==OBS_ASSEMBLY_OK)
        return envelope_valid(g,src,now,out)?OBS_REG_OK:OBS_REG_INVALID;
    if(rc==OBS_ASSEMBLY_OVERFLOW) return OBS_REG_OVERFLOW;
    if(rc==OBS_ASSEMBLY_AMBIGUOUS || rc==OBS_ASSEMBLY_INVALID || rc==OBS_ASSEMBLY_SCOPE)
        return OBS_REG_INVALID;
    return OBS_REG_UNAVAILABLE;
}
static enum obs_reg_status reject(struct obs_lease_gate *g,uint64_t now,enum obs_reg_status rc)
{
    if(rc==OBS_REG_INVALID || rc==OBS_REG_CLOCK || rc==OBS_REG_OVERFLOW)
        return stop(g,rc);
    return revoke(g,now,rc);
}
/* While the previous census is retained, apply the same fundamental
 * lifetime fences as the strict Registry. After revocation only proof
 * watermarks remain; no historical client rows are retained. */
static bool forward_context(const struct obs_census *old,const struct obs_census *next)
{
    for(unsigned int i=0;i<next->ap_count;++i)
        for(unsigned int j=0;j<old->ap_count;++j) {
            struct obs_ap a=old->aps[j].ap,b=next->aps[i].ap;
            if(a.id==b.id && (b.generation<a.generation ||
               (b.generation==a.generation && b.frequency_mhz!=a.frequency_mhz)))
                return false;
        }
    for(unsigned int i=0;i<next->client_count;++i)
        for(unsigned int j=0;j<old->client_count;++j) {
            const struct obs_census_client *a=&old->clients[j],*b=&next->clients[i];
            if(a->entry_lifetime==b->entry_lifetime &&
               (a->client!=b->client || a->receiver.id!=b->receiver.id || b->epoch<a->epoch))
                return false;
        }
    return true;
}
/* Identity comparison excludes freshness tokens and row order, not
 * association identity, AP context, expected scope or membership. */
static bool stable_context(const struct obs_census *a,const struct obs_census *b)
{
    if(a->ap_count!=b->ap_count || a->client_count!=b->client_count) return false;
    for(unsigned int i=0;i<a->ap_count;++i) {
        const struct obs_census_ap *x=&a->aps[i],*y=&b->aps[i];
        if(!same_ap(x->ap,y->ap) || x->scope_id!=y->scope_id ||
           x->associated!=y->associated) return false;
    }
    for(unsigned int i=0;i<a->client_count;++i) {
        const struct obs_census_client *x=&a->clients[i];
        bool found=false;
        for(unsigned int j=0;j<b->client_count;++j) {
            const struct obs_census_client *y=&b->clients[j];
            if(x->client==y->client && x->entry_lifetime==y->entry_lifetime &&
               x->epoch==y->epoch && same_ap(x->receiver,y->receiver)) found=true;
        }
        if(!found) return false;
    }
    return true;
}
static enum obs_reg_status commit(struct obs_lease_gate *g,uint64_t session,
    uint64_t generation,uint64_t now,const struct obs_lease_sources *src,
    bool synthetic_uninterrupted)
{
    enum obs_reg_status rc=writer(g,session,generation,now);
    if(rc!=OBS_REG_OK) return rc;
    struct obs_leased_census next={0};
    rc=assemble(g,src,now,&next);
    if(rc!=OBS_REG_OK) return reject(g,now,rc);
    const struct obs_continuity_record *p=&next.proof,*high=&g->high;
    if(high->lease_id && p->lease_id==high->lease_id) {
        if(!same_proof(p,high)) return stop(g,OBS_REG_INVALID);
        if(!g->ready) return OBS_REG_RETRY;
        if(!same_census(&g->active.census,&next.census)) return stop(g,OBS_REG_INVALID);
        return OBS_REG_OK; /* exact repeat never rewrites original evidence */
    }
    if(high->lease_id) {
        if(p->lease_id<high->lease_id || p->validated_ms<=high->validated_ms ||
           p->completed_ms<high->completed_ms || p->revision<high->revision ||
           p->count!=high->count) return stop(g,OBS_REG_INVALID);
        for(unsigned int i=0;i<p->count;++i)
            if(p->capture_ids[i]<=high->capture_ids[i] ||
               p->capture_ms[i]<high->capture_ms[i]) return stop(g,OBS_REG_INVALID);
    }
    if(g->ready && !forward_context(&g->active.census,&next.census))
        return stop(g,OBS_REG_INVALID);
    if(p->validated_ms<g->floor_ms) return revoke(g,now,OBS_REG_RETRY);
    /* No assumption that current sources prove the old lease. The
     * special caller attests the direct transition in a synthetic model;
     * an observed loss tick already clears ready and forces reset.
     * A skipped proof or delayed acceptance across expiry also resets. */
    bool retain=synthetic_uninterrupted && g->ready &&
        high->lease_id!=UINT64_MAX && p->lease_id==high->lease_id+1 &&
        now>=high->validated_ms && now-high->validated_ms<OBS_REG_TTL_MS &&
        p->revision==high->revision && p->validated_ms>=g->active.census.now_ms &&
        stable_context(&g->active.census,&next.census);
    if(!advance(g,now,!retain)) return OBS_REG_OVERFLOW;
    next.census.generation=g->generation;
    g->active=next; g->high=*p; g->ready=true;
    return OBS_REG_CHANGED;
}
enum obs_reg_status obs_lease_gate_commit(struct obs_lease_gate *g,uint64_t session,
    uint64_t generation,uint64_t now,const struct obs_lease_sources *src)
{
    return commit(g,session,generation,now,src,false);
}
#ifndef USTEER_OBSERVER_RUNTIME_ONLY
enum obs_reg_status obs_lease_gate_commit_synthetic_uninterrupted(struct obs_lease_gate *g,
    uint64_t session,uint64_t generation,uint64_t now,const struct obs_lease_sources *src)
{
    return commit(g,session,generation,now,src,true);
}
#endif
enum obs_reg_status obs_lease_gate_read(const struct obs_lease_gate *g,uint64_t session,
    uint64_t generation,uint64_t now,const struct obs_lease_sources *src,
    struct obs_leased_census *out,uint64_t *ttl)
{
    if(!out || !ttl) return OBS_REG_INVALID;
    memset(out,0,sizeof(*out)); *ttl=0;
    enum obs_reg_status rc=identity(g,session,generation,now);
    if(rc!=OBS_REG_OK) return rc;
    if(!g->ready) return OBS_REG_UNAVAILABLE;
    struct obs_leased_census current={0};
    rc=assemble(g,src,now,&current);
    if(rc!=OBS_REG_OK) return rc;
    if(!same_proof(&g->active.proof,&current.proof)) {
        if(current.proof.lease_id<=g->high.lease_id) return OBS_REG_INVALID;
        return OBS_REG_RETRY;
    }
    if(!same_census(&g->active.census,&current.census)) return OBS_REG_INVALID;
    if(now<g->high.validated_ms || now-g->high.validated_ms>=OBS_REG_TTL_MS)
        return OBS_REG_EXPIRED;
    *ttl=OBS_REG_TTL_MS-(now-g->high.validated_ms);
    *out=g->active;
    return OBS_REG_OK;
}
enum obs_reg_status obs_lease_gate_tick(struct obs_lease_gate *g,uint64_t session,
    uint64_t generation,uint64_t now,const struct obs_lease_sources *src)
{
    enum obs_reg_status rc=writer(g,session,generation,now);
    if(rc!=OBS_REG_OK) return rc;
    struct obs_leased_census unused;
    uint64_t ttl;
    if(!g->ready) {
        /* Even without an active lease, terminal source loss must not
         * permit later rebinding of the same session. */
        rc=assemble(g,src,now,&unused);
        return rc==OBS_REG_OK?OBS_REG_UNAVAILABLE:reject(g,now,rc);
    }
    rc=obs_lease_gate_read(g,session,generation,now,src,&unused,&ttl);
    return rc==OBS_REG_OK?rc:reject(g,now,rc);
}
enum obs_reg_status obs_lease_gate_invalidate(struct obs_lease_gate *g,uint64_t session,
    uint64_t generation,uint64_t now)
{
    enum obs_reg_status rc=writer(g,session,generation,now);
    if(rc!=OBS_REG_OK) return rc;
    if(!g->ready) {
        g->floor_ms=now;
        return OBS_REG_UNAVAILABLE;
    }
    return revoke(g,now,OBS_REG_CHANGED);
}
enum obs_reg_status obs_lease_gate_stop(struct obs_lease_gate *g,uint64_t session,
    uint64_t generation,uint64_t now)
{
    enum obs_reg_status rc=writer(g,session,generation,now);
    return rc==OBS_REG_OK?stop(g,OBS_REG_UNAVAILABLE):rc;
}

enum obs_reg_status obs_lease_gate_lookup(const struct obs_lease_gate *g,
    uint64_t session,uint64_t generation,uint64_t client,uint64_t now,
    const struct obs_lease_sources *src,struct obs_registered_context *out)
{
    if(!out) return OBS_REG_INVALID;
    memset(out,0,sizeof(*out));
    if(!client) return OBS_REG_INVALID;
    struct obs_leased_census verified;
    uint64_t ttl;
    enum obs_reg_status rc=obs_lease_gate_read(g,session,generation,now,src,&verified,&ttl);
    if(rc!=OBS_REG_OK) return rc;
    const struct obs_census *c=&verified.census;
    for(unsigned int i=0;i<c->client_count;++i) {
        const struct obs_census_client *cl=&c->clients[i];
        if(cl->client!=client) continue;
        for(unsigned int j=0;j<c->ap_count;++j) {
            const struct obs_census_ap *ap=&c->aps[j];
            if(!same_ap(ap->ap,cl->receiver)) continue;
            out->context=(struct obs_context){.session=session,.client=client,
                .lifecycle=cl->entry_lifetime,.epoch=cl->epoch,.receiver=cl->receiver,
                .target=cl->receiver,.settled=true,.associated=true,.local_scope=true};
            out->generation=generation; out->scope_id=ap->scope_id; out->validity_ms=ttl;
            return OBS_REG_OK;
        }
        return OBS_REG_INVALID;
    }
    return OBS_REG_NOT_FOUND;
}

enum obs_reg_status obs_lease_gate_evaluation_lookup(const struct obs_lease_gate *g,
    uint64_t session,uint64_t proof_generation,uint64_t evaluation_generation,
    uint64_t client,uint64_t now,const struct obs_lease_sources *src,
    struct obs_registered_context *out)
{
    if(!out) return OBS_REG_INVALID;
    memset(out,0,sizeof(*out));
    if(!g || !evaluation_generation) return OBS_REG_INVALID;
    if(evaluation_generation!=g->evaluation_generation) return OBS_REG_RETRY;
    enum obs_reg_status rc=obs_lease_gate_lookup(g,session,proof_generation,client,now,src,out);
    if(rc==OBS_REG_OK) out->generation=evaluation_generation;
    return rc;
}
