/* SPDX-License-Identifier: GPL-2.0-only */
#include "coordinator_internal.h"
#include <string.h>
typedef char coord_budget[sizeof(struct obs_coordinator)<=128u*1024u?1:-1];
static bool same_ap(struct obs_ap a,struct obs_ap b)
{
    return a.id==b.id && a.generation==b.generation && a.frequency_mhz==b.frequency_mhz;
}
enum obs_reg_status obs_core_stop(struct obs_coord_core *c,enum obs_reg_status reason)
{
    /* Terminal fence: preserve session and counters, erase all dependent
     * data even when no strictly newer generation can be allocated. */
    c->stopped=true; c->terminal=reason;
    memset(c->history.slots,0,sizeof(c->history.slots));
    c->history.used=0; c->history.context_blocked=true;
    memset(c->decisions,0,sizeof(c->decisions));
    memset(c->evaluated,0,sizeof(c->evaluated));
    memset(c->evaluated_horizon,0,sizeof(c->evaluated_horizon));
    memset(&c->snapshot.snapshot,0,sizeof(c->snapshot.snapshot));
    c->snapshot.fenced=true;
    if(reason==OBS_REG_CLOCK) {
        c->history.clock_blocked=true; c->snapshot.clock_blocked=true;
    }
    return reason;
}

enum obs_reg_status obs_core_init(struct obs_coord_core *c,uint64_t session,uint64_t now)
{
    if(!session || c->session) return OBS_REG_INVALID;
    memset(c,0,sizeof(*c));
    c->session=session;
    c->proof_generation=c->evaluation_generation=1;
    c->last_now=c->evaluation_floor_ms=now;
    if(obs_history_begin(&c->history,session,1,now)!=OBS_H_OK ||
       obs_snapshot_init(&c->snapshot,session)!=OBS_SNAP_OK)
        return obs_core_stop(c,OBS_REG_INVALID);
    return OBS_REG_OK;
}
enum obs_reg_status obs_core_sync(struct obs_coord_core *c,uint64_t proof,uint64_t evaluation,
    uint64_t now,enum obs_reg_status status)
{
    if(c->stopped) return c->terminal;
    if(proof<c->proof_generation || evaluation<c->evaluation_generation ||
       now<c->last_now || (evaluation!=c->evaluation_generation && proof==c->proof_generation))
        return obs_core_stop(c,OBS_REG_INVALID);
    c->last_now=now;
    if(proof!=c->proof_generation) {
        if(obs_snapshot_invalidate(&c->snapshot,c->proof_generation,now)!=OBS_SNAP_OK)
            return obs_core_stop(c,OBS_REG_OVERFLOW);
        memset(c->evaluated,0,sizeof(c->evaluated));
        c->proof_generation=proof;
    }
    if(evaluation!=c->evaluation_generation) {
        if(obs_history_begin(&c->history,c->session,evaluation,now)!=OBS_H_OK)
            return obs_core_stop(c,OBS_REG_CLOCK);
        memset(c->decisions,0,sizeof(c->decisions));
        memset(c->evaluated_horizon,0,sizeof(c->evaluated_horizon));
        c->evaluation_floor_ms=now;
        c->evaluation_generation=evaluation;
    }
    return status;
}
static bool target_in_scope(const struct obs_census *c,struct obs_ap ap,uint64_t scope)
{
    for(unsigned int i=0;i<c->ap_count;++i)
        if(same_ap(c->aps[i].ap,ap) &&
           c->aps[i].scope_id==scope) return true;
    return false;
}
static bool context_valid(const struct obs_census *c,const struct obs_context *x,
    const struct obs_registered_context *out)
{
    return out &&
        x->settled && x->associated && x->local_scope &&
        x->lifecycle==out->context.lifecycle && x->epoch==out->context.epoch &&
        same_ap(x->receiver,out->context.receiver) &&
        target_in_scope(c,x->target,out->scope_id);
}
static bool discard_publication(struct obs_coord_core *c,uint64_t generation,uint64_t now)
{
    if(!c->snapshot.snapshot.ready) return true;
    if(obs_snapshot_discard(&c->snapshot,generation,now)==OBS_SNAP_OK) return true;
    (void)obs_core_stop(c,OBS_REG_OVERFLOW);
    return false;
}
enum obs_history_status obs_core_ingest(struct obs_coord_core *c,const struct obs_census *census,
    const struct obs_registered_context *ctx,uint64_t capture_id,const struct obs_input *in,bool *revoke)
{
    *revoke=false;
    uint64_t generation=c->evaluation_generation;
    /* No read-side reconstruction or use of pre-boundary evidence. */
    if(!in->collection_time_present || in->collected_ms<c->evaluation_floor_ms ||
       (in->replay_verified && in->rf_ms<c->evaluation_floor_ms))
        return OBS_H_INVALID;
    if(!context_valid(census,&in->current,ctx)) {
        *revoke=true;
        return OBS_H_INVALID;
    }
    enum obs_history_status hr=obs_history_ingest(&c->history,generation,capture_id,in);
    /* DUPLICATE can mean a new collection with repeated RF identity.
     * Conservatively revoke even an exact repeated capture; never renew. */
    if(hr==OBS_H_OK || hr==OBS_H_COLLECTION_ONLY || hr==OBS_H_DUPLICATE) {
        memset(c->evaluated,0,sizeof(c->evaluated));
        if(!discard_publication(c,c->proof_generation,in->now_ms)) return OBS_H_GENERATION;
    }
    if(hr==OBS_H_INVALID || hr==OBS_H_CLOCK || hr==OBS_H_FULL || c->history.context_blocked) {
        /* Contradictory accepted evidence must not leave a public result
         * based on the previous history. Conservative global revocation. */
        *revoke=true;
    }
    return hr;
}
enum obs_reg_status obs_core_evaluate(struct obs_coord_core *c,const struct obs_census *census,
    const struct obs_registered_context *ctx,const struct obs_inventory *v,struct obs_decision *out,bool *revoke)
{
    *revoke=false;
    if(v->captured_ms<c->evaluation_floor_ms) return OBS_REG_INVALID;
    if(!context_valid(census,&v->current,ctx) ||
       !same_ap(v->current.target,v->current.receiver) || v->scope_id!=ctx->scope_id ||
       v->count>OBS_CANDIDATE_MAX || !v->ttl_ms ||
       v->captured_ms>v->now_ms || v->now_ms-v->captured_ms>=v->ttl_ms) goto invalid;
    for(unsigned int i=0;i<v->count;++i)
        if(!target_in_scope(census,v->rows[i].ap,ctx->scope_id)) goto invalid;
    struct obs_decision_state *s=NULL;
    for(unsigned int i=0;i<OBS_REG_CLIENT_MAX;++i) {
        struct obs_decision_state *x=&c->decisions[i];
        if(x->bound && x->context.client==v->current.client) { s=x; break; }
        if(!x->bound && !s) s=x;
    }
    if(!s) goto invalid;
    if(!discard_publication(c,c->proof_generation,v->now_ms)) return c->terminal;
    unsigned int slot=(unsigned int)(s-c->decisions);
    /* Do not carry accumulated dwell across an interval where the
     * previous evaluation's dependencies were no longer all fresh.
     * A fresh observation at or after the deadline cannot prove that
     * the intervening interval was continuously eligible. */
    if(s->bound && (!c->evaluated_horizon[slot].validity_ms ||
       v->now_ms<c->evaluated_horizon[slot].at_ms ||
       v->now_ms-c->evaluated_horizon[slot].at_ms>=c->evaluated_horizon[slot].validity_ms))
        /* Reset only accumulated progression, never a sticky context or
         * clock fence. In particular expiry cannot authorize a changed
         * comparison domain within the same Registry generation. */
        *s=(struct obs_decision_state){.context=s->context,.generation=s->generation,
            .scope_id=s->scope_id,.domain=s->domain,.last_now=s->last_now,
            .bound=s->bound,.blocked=s->blocked,.clock_blocked=s->clock_blocked};
    *out=obs_decide(s,&c->history,v,true);
    uint32_t candidate_freq=0;
    if(out->candidate_id) {
        for(unsigned int i=0;i<v->count;++i)
            if(v->rows[i].ap.id==out->candidate_id) candidate_freq=v->rows[i].ap.frequency_mhz;
        if(!candidate_freq) goto invalid;
    }
    uint64_t ttl=v->ttl_ms-(v->now_ms-v->captured_ms);
    if(ttl>ctx->validity_ms) ttl=ctx->validity_ms;
    if(ttl>OBS_SNAPSHOT_TTL_MS) ttl=OBS_SNAPSHOT_TTL_MS;
    /* Recompute the pure comparison at the same immutable history/time.
     * Include every candidate (including capacity-based exclusions), not
     * merely the winner. No read-time renewal. */
    struct obs_comparison cmp=obs_compare_candidates(&c->history,v);
    if(!cmp.validity_ms) ttl=1;
    else if(cmp.validity_ms<ttl) ttl=cmp.validity_ms;
    if(out->candidate_id) {
        if(cmp.status!=OBS_COMPARE_COMPARABLE || cmp.best_id!=out->candidate_id) goto invalid;
        for(unsigned int i=0;i<cmp.count;++i) {
            const struct obs_candidate_result *row=&cmp.rows[i];
            if(row->status!=OBS_CAND_COMPARABLE) continue;
            const struct obs_history_summary *streams[]={&row->reference,&row->target};
            for(unsigned int j=0;j<2;++j) {
                uint64_t age=streams[j]->newest_rf_age_ms;
                if(age<OBS_PAIR_GAP_MS && OBS_PAIR_GAP_MS-age<ttl)
                    ttl=OBS_PAIR_GAP_MS-age;
            }
        }
    }
    c->evaluated_horizon[slot].at_ms=v->now_ms;
    c->evaluated_horizon[slot].validity_ms=ttl;
    c->evaluated[slot]=(struct obs_publish_row){
        .association_key=ctx->context.lifecycle,.context_generation=c->proof_generation,
        .evaluation_ms=v->now_ms,.validity_ms=ttl,.decision=*out,
        .current_frequency=ctx->context.receiver.frequency_mhz,.candidate_frequency=candidate_freq};
    return OBS_REG_OK;
invalid:
    *out=(struct obs_decision){.status=OBS_DEC_INSUFFICIENT,.reason=OBS_DEC_R_CONTEXT};
    *revoke=true;
    return OBS_REG_INVALID;
}
enum obs_snapshot_status obs_core_snap_status(enum obs_reg_status rc)
{
    switch(rc) {
    case OBS_REG_RETRY: return OBS_SNAP_RETRY;
    case OBS_REG_CLOCK: return OBS_SNAP_CLOCK;
    case OBS_REG_EXPIRED: return OBS_SNAP_EXPIRED;
    case OBS_REG_OVERFLOW: return OBS_SNAP_OVERFLOW;
    case OBS_REG_UNAVAILABLE: return OBS_SNAP_UNAVAILABLE;
    default: return OBS_SNAP_INVALID;
    }
}
enum obs_snapshot_status obs_core_publish(struct obs_coord_core *c,const struct obs_census *census,
    uint64_t now,uint64_t ttl,bool *revoke)
{
    *revoke=false;
    uint64_t generation=c->proof_generation;
    if(c->snapshot.snapshot.ready &&
       c->snapshot.snapshot.context_generation==generation &&
       c->snapshot.snapshot.published_ms==now) return OBS_SNAP_RETRY;
    struct obs_publish p={.context_generation=generation,.now_ms=now,
        .complete=true,.count=census->client_count};
    for(unsigned int i=0;i<p.count;++i) {
        const struct obs_census_client *cl=&census->clients[i];
        const struct obs_publish_row *row=NULL;
        for(unsigned int j=0;j<OBS_REG_CLIENT_MAX;++j)
            if(c->evaluated[j].association_key==cl->entry_lifetime) {
                row=&c->evaluated[j]; break;
            }
        if(!row || row->context_generation!=generation ||
           row->evaluation_ms!=now || row->evaluation_ms<c->evaluation_floor_ms ||
           row->current_frequency!=cl->receiver.frequency_mhz)
            return OBS_SNAP_UNAVAILABLE;
        p.rows[i]=*row;
        if(p.rows[i].validity_ms>ttl) p.rows[i].validity_ms=ttl;
    }
    enum obs_snapshot_status sr=obs_snapshot_publish(&c->snapshot,&p);
    if(sr!=OBS_SNAP_OK) {
        if(sr==OBS_SNAP_OVERFLOW && c->snapshot.generation==UINT64_MAX)
            (void)obs_core_stop(c,OBS_REG_OVERFLOW);
        else *revoke=true;
    }
    if(sr==OBS_SNAP_OK && c->snapshot.snapshot.validity_ms>ttl)
        c->snapshot.snapshot.validity_ms=ttl;
    return sr;
}

enum obs_snapshot_status obs_core_read(const struct obs_coord_core *c,
    const struct obs_page_request *q,uint64_t now,struct obs_page *out)
{
    if(c->stopped) return obs_core_snap_status(c->terminal);
    if(now<c->last_now) return OBS_SNAP_CLOCK;
    if(c->snapshot.snapshot.ready &&
       c->snapshot.snapshot.context_generation!=c->proof_generation) return OBS_SNAP_UNAVAILABLE;
    return obs_snapshot_read(&c->snapshot,q,now,true,out);
}

/* Strict Registry owner: leased census never enters the Registry. */
static enum obs_reg_status stop(struct obs_coordinator *c,enum obs_reg_status reason)
{
    c->registry.ready=false; c->registry.blocked=true;
    memset(&c->registry.active,0,sizeof(c->registry.active));
    return obs_core_stop(&c->core,reason);
}
static enum obs_reg_status boundary(struct obs_coordinator *c,uint64_t now,enum obs_reg_status rc)
{
    if(c->registry.blocked) return stop(c,rc);
    rc=obs_core_sync(&c->core,c->registry.generation,c->registry.generation,now,rc);
    return c->core.stopped?stop(c,rc):rc;
}
enum obs_reg_status obs_coord_init(struct obs_coordinator *c,uint64_t session,uint64_t now)
{
    if(!c || !session || c->registry.session) return OBS_REG_INVALID;
    memset(c,0,sizeof(*c));
    if(obs_registry_init(&c->registry,session,now)!=OBS_REG_OK ||
       obs_core_init(&c->core,session,now)!=OBS_REG_OK) return stop(c,OBS_REG_INVALID);
    return OBS_REG_OK;
}
static enum obs_reg_status writer(struct obs_coordinator *c,uint64_t session,
    uint64_t generation,uint64_t now)
{
    if(!c || !session || !generation || !c->registry.session) return OBS_REG_INVALID;
    if(session!=c->registry.session || generation!=c->registry.generation) return OBS_REG_RETRY;
    if(c->core.stopped) return c->core.terminal;
    if(now<c->core.last_now) return stop(c,OBS_REG_CLOCK);
    c->core.last_now=now;
    return OBS_REG_OK;
}
enum obs_reg_status obs_coord_invalidate(struct obs_coordinator *c,uint64_t session,
    uint64_t generation,uint64_t now)
{
    enum obs_reg_status rc=writer(c,session,generation,now);
    if(rc!=OBS_REG_OK) return rc;
    rc=obs_registry_invalidate(&c->registry,generation,now);
    return boundary(c,now,rc);
}
enum obs_reg_status obs_coord_tick(struct obs_coordinator *c,uint64_t session,
    uint64_t generation,uint64_t now)
{
    enum obs_reg_status rc=writer(c,session,generation,now);
    uint64_t ttl;
    if(rc!=OBS_REG_OK) return rc;
    rc=obs_registry_check(&c->registry,session,generation,now,&ttl);
    if(rc==OBS_REG_EXPIRED) {
        enum obs_reg_status revoked=obs_coord_invalidate(c,session,generation,now);
        return revoked==OBS_REG_CHANGED?OBS_REG_EXPIRED:revoked;
    }
    return rc;
}
enum obs_reg_status obs_coord_commit(struct obs_coordinator *c,const struct obs_census *in)
{
    if(!in) return OBS_REG_INVALID;
    enum obs_reg_status rc=obs_coord_tick(c,in->session,in->generation,in->now_ms);
    if(rc!=OBS_REG_OK && rc!=OBS_REG_UNAVAILABLE) return rc;
    rc=obs_registry_commit(&c->registry,in);
    return boundary(c,in->now_ms,rc);
}

enum obs_history_status obs_coord_ingest(struct obs_coordinator *c,
    uint64_t generation,uint64_t capture_id,const struct obs_input *in)
{
    if(!in) return OBS_H_INVALID;
    enum obs_reg_status rc=obs_coord_tick(c,in->current.session,generation,in->now_ms);
    if(rc!=OBS_REG_OK) return rc==OBS_REG_CLOCK?OBS_H_CLOCK:OBS_H_GENERATION;
    struct obs_registered_context ctx;
    rc=obs_registry_lookup(&c->registry,in->current.session,generation,in->current.client,in->now_ms,&ctx);
    bool revoke;
    enum obs_history_status hr=obs_core_ingest(&c->core,&c->registry.active,
        rc==OBS_REG_OK?&ctx:NULL,capture_id,in,&revoke);
    if(c->core.stopped) (void)stop(c,c->core.terminal);
    else if(revoke) (void)obs_coord_invalidate(c,in->current.session,generation,in->now_ms);
    return hr;
}
enum obs_reg_status obs_coord_evaluate(struct obs_coordinator *c,
    const struct obs_inventory *v,struct obs_decision *out)
{
    if(!out) return OBS_REG_INVALID;
    *out=(struct obs_decision){.status=OBS_DEC_INSUFFICIENT,.reason=OBS_DEC_R_CONTEXT};
    if(!v) return OBS_REG_INVALID;
    enum obs_reg_status rc=obs_coord_tick(c,v->current.session,v->generation,v->now_ms);
    if(rc!=OBS_REG_OK) return rc;
    struct obs_registered_context ctx;
    rc=obs_registry_lookup(&c->registry,v->current.session,v->generation,v->current.client,v->now_ms,&ctx);
    bool revoke;
    rc=obs_core_evaluate(&c->core,&c->registry.active,rc==OBS_REG_OK?&ctx:NULL,v,out,&revoke);
    if(c->core.stopped) (void)stop(c,c->core.terminal);
    else if(revoke) (void)obs_coord_invalidate(c,v->current.session,v->generation,v->now_ms);
    return rc;
}
enum obs_snapshot_status obs_coord_publish(struct obs_coordinator *c,
    uint64_t session,uint64_t generation,uint64_t now)
{
    enum obs_reg_status rc=obs_coord_tick(c,session,generation,now);
    if(rc!=OBS_REG_OK) return obs_core_snap_status(rc);
    uint64_t ttl;
    if(obs_registry_check(&c->registry,session,generation,now,&ttl)!=OBS_REG_OK)
        return OBS_SNAP_UNAVAILABLE;
    bool revoke;
    enum obs_snapshot_status sr=obs_core_publish(&c->core,&c->registry.active,now,ttl,&revoke);
    if(c->core.stopped) (void)stop(c,c->core.terminal);
    else if(revoke) (void)obs_coord_invalidate(c,session,generation,now);
    return sr;
}
enum obs_snapshot_status obs_coord_read(const struct obs_coordinator *c,
    const struct obs_page_request *q,uint64_t now,bool authorized,struct obs_page *out)
{
    uint64_t ttl;
    if(!out) return OBS_SNAP_INVALID;
    memset(out,0,sizeof(*out));
    if(!authorized) return OBS_SNAP_DENIED;
    if(!c || !q || !c->registry.session) return OBS_SNAP_INVALID;
    if(c->core.stopped) return obs_core_snap_status(c->core.terminal);
    if(now<c->core.last_now) return OBS_SNAP_CLOCK;
    enum obs_reg_status rc=obs_registry_check(&c->registry,c->registry.session,
        c->registry.generation,now,&ttl);
    if(rc!=OBS_REG_OK) return obs_core_snap_status(rc);
    return obs_core_read(&c->core,q,now,out);
}
