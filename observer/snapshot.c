/* SPDX-License-Identifier: GPL-2.0-only */
#include "snapshot.h"
#include <string.h>

typedef char snapshot_budget_check[sizeof(struct obs_snapshot_store)<=OBS_SNAPSHOT_BUDGET?1:-1];
typedef char page_budget_check[sizeof(struct obs_page)<=OBS_RESPONSE_BUDGET?1:-1];
typedef char total_budget_check[
    sizeof(struct obs_history)+OBS_HISTORY_SLOTS*sizeof(struct obs_decision_state)+
    sizeof(struct obs_snapshot_store)+sizeof(struct obs_inventory)+
    sizeof(struct obs_comparison)+sizeof(struct obs_decision)+
    sizeof(struct obs_publish)+sizeof(struct obs_page)<=256u*1024u?1:-1];

enum obs_snapshot_status obs_snapshot_init(struct obs_snapshot_store *s,uint64_t instance)
{
    if (!s || !instance || s->instance)
        return OBS_SNAP_INVALID;
    *s=(struct obs_snapshot_store){.instance=instance};
    return OBS_SNAP_OK;
}

static void revoke(struct obs_snapshot_store *s)
{
    memset(&s->snapshot,0,sizeof(s->snapshot));
}

static enum obs_snapshot_status writer_begin(struct obs_snapshot_store *s,
    uint64_t context_generation,uint64_t now)
{
    if (!s || !s->instance || !context_generation)
        return OBS_SNAP_INVALID;
    if (s->clock_blocked)
        return OBS_SNAP_CLOCK;
    if (context_generation<s->context_generation)
        return OBS_SNAP_RETRY;
    if (now<s->last_now) {
        revoke(s);
        s->clock_blocked=true;
        return OBS_SNAP_CLOCK;
    }
    revoke(s);
    if (context_generation>s->context_generation) {
        s->evaluation_floor_ms=s->last_now;
        s->fenced=false;
    }
    s->last_now=now;
    s->context_generation=context_generation;
    if (s->generation==UINT64_MAX)
        return OBS_SNAP_OVERFLOW;
    ++s->generation;
    return OBS_SNAP_OK;
}

enum obs_snapshot_status obs_snapshot_invalidate(struct obs_snapshot_store *s,
    uint64_t context_generation,uint64_t now)
{
    enum obs_snapshot_status rc=writer_begin(s,context_generation,now);
    if (rc==OBS_SNAP_OK) {
        s->fenced=true;
        s->evaluation_floor_ms=now;
    }
    return rc;
}

enum obs_snapshot_status obs_snapshot_discard(struct obs_snapshot_store *s,
    uint64_t context_generation,uint64_t now)
{
    if(!s || s->fenced || s->context_generation!=context_generation)
        return OBS_SNAP_INVALID;
    enum obs_snapshot_status rc=writer_begin(s,context_generation,now);
    if(rc==OBS_SNAP_OK) s->evaluation_floor_ms=now;
    return rc;
}

static bool decision_valid(const struct obs_decision *d)
{
    if (d->pairs<=1u && d->sustained_ms)
        return false;
    switch (d->status) {
    case OBS_DEC_INSUFFICIENT:
        if (d->reason==OBS_DEC_R_COMPARISON)
            return d->comparison_reasons!=0;
        return !d->comparison_reasons &&
            (d->reason==OBS_DEC_R_DISABLED || d->reason==OBS_DEC_R_CONTEXT ||
             d->reason==OBS_DEC_R_CLOCK || d->reason==OBS_DEC_R_DISCONTINUITY);
    case OBS_DEC_NO_CANDIDATE:
        return d->reason==OBS_DEC_R_NO_CANDIDATE && !d->comparison_reasons;
    case OBS_DEC_STAY:
        return d->reason==OBS_DEC_R_MARGIN && !d->pairs &&
            d->delta_x4<OBS_ENTER_X4;
    case OBS_DEC_OBSERVE:
        switch (d->reason) {
        case OBS_DEC_R_TEMPORAL: case OBS_DEC_R_VARIABILITY:
            return !d->pairs && d->delta_x4>=OBS_EXIT_X4;
        case OBS_DEC_R_DWELL: case OBS_DEC_R_DISCONTINUITY:
            return d->pairs && d->delta_x4>=OBS_ENTER_X4 &&
                (d->pairs<OBS_PAIR_MIN || d->sustained_ms<OBS_DWELL_MS);
        case OBS_DEC_R_REPEATED:
            return d->pairs && d->delta_x4>=OBS_ENTER_X4 &&
                (d->pairs<OBS_PAIR_MIN || d->sustained_ms<OBS_DWELL_MS);
        case OBS_DEC_R_UNPAIRED:
            return d->pairs && d->delta_x4>=OBS_EXIT_X4;
        default:
            return false;
        }
    case OBS_DEC_WOULD_CONSIDER:
        return (d->reason==OBS_DEC_R_SUSTAINED || d->reason==OBS_DEC_R_REPEATED) &&
            d->pairs==OBS_PAIR_MIN && d->sustained_ms>=OBS_DWELL_MS &&
            d->delta_x4>=OBS_EXIT_X4;
    default:
        return false;
    }
}

static bool row_valid(const struct obs_publish_row *r,uint64_t now,
                      uint64_t generation,uint64_t floor)
{
    const struct obs_decision *d=&r->decision;
    bool compared=d->status==OBS_DEC_STAY || d->status==OBS_DEC_OBSERVE ||
        d->status==OBS_DEC_WOULD_CONSIDER;
    if (!r->association_key || !r->validity_ms ||
        r->context_generation!=generation || r->evaluation_ms<floor ||
        r->evaluation_ms>now || now-r->evaluation_ms>=r->validity_ms ||
        now-r->evaluation_ms>=OBS_SNAPSHOT_TTL_MS ||
        !obs_frequency_supported(r->current_frequency) ||
        d->status<OBS_DEC_INSUFFICIENT || d->status>OBS_DEC_WOULD_CONSIDER ||
        d->reason<OBS_DEC_R_DISABLED || d->reason>OBS_DEC_R_SUSTAINED ||
        d->pairs>OBS_PAIR_MIN || d->sustained_ms>r->evaluation_ms ||
        d->comparison_reasons & ~UINT32_C(0x3fff))
        return false;
    if (compared) {
        if (!d->candidate_id || !obs_frequency_supported(r->candidate_frequency) ||
            d->delta_x4 < -508 || d->delta_x4 > 508 || d->comparison_reasons)
            return false;
    } else if (d->candidate_id || r->candidate_frequency || d->delta_x4 ||
               d->pairs || d->sustained_ms)
        return false;
    return decision_valid(d);
}

static struct obs_public_row project(const struct obs_publish_row *r,unsigned int id)
{
    const struct obs_decision *d=&r->decision;
    return (struct obs_public_row){
        .row_id=id,.evaluation_ms=r->evaluation_ms,.validity_ms=r->validity_ms,
        .current_frequency=r->current_frequency,.candidate_frequency=r->candidate_frequency,
        .status=d->status,.reason=d->reason,.comparison_reasons=d->comparison_reasons,
        .delta_x4=d->delta_x4,.pairs=d->pairs,.sustained_ms=d->sustained_ms,
        .comparison_known=d->candidate_id!=0
    };
}

/* Sort only by projected values. Private keys are used for duplicate
 * rejection, never for public order. Equal projections are indistinguishable.
 * This removes key-order leakage, not inference from legitimate measurements. */
static bool public_before(const struct obs_publish_row *a,const struct obs_publish_row *b)
{
    const struct obs_decision *x=&a->decision,*y=&b->decision;
#define OBS_ORDER(lhs,rhs) if ((lhs)!=(rhs)) return (lhs)<(rhs)
    OBS_ORDER(x->status,y->status);
    OBS_ORDER(x->reason,y->reason);
    OBS_ORDER(a->current_frequency,b->current_frequency);
    OBS_ORDER(a->candidate_frequency,b->candidate_frequency);
    OBS_ORDER(x->delta_x4,y->delta_x4);
    OBS_ORDER(x->comparison_reasons,y->comparison_reasons);
    OBS_ORDER(x->pairs,y->pairs);
    OBS_ORDER(x->sustained_ms,y->sustained_ms);
    OBS_ORDER(a->evaluation_ms,b->evaluation_ms);
    OBS_ORDER(a->validity_ms,b->validity_ms);
#undef OBS_ORDER
    return false;
}

enum obs_snapshot_status obs_snapshot_publish(struct obs_snapshot_store *s,
    const struct obs_publish *p)
{
    unsigned int order[OBS_SNAPSHOT_ROWS],i,j;
    uint64_t ttl=OBS_SNAPSHOT_TTL_MS;
    enum obs_snapshot_status rc;
    if (!p)
        return OBS_SNAP_INVALID;
    if (s && s->fenced && !s->clock_blocked &&
        p->context_generation<=s->context_generation)
        return OBS_SNAP_RETRY;
    rc=writer_begin(s,p->context_generation,p->now_ms);
    if (rc!=OBS_SNAP_OK)
        return rc;
    if (!p->complete || p->count>OBS_SNAPSHOT_ROWS)
        return OBS_SNAP_OVERFLOW;
    for (i=0;i<p->count;++i) {
        const struct obs_publish_row *r=&p->rows[i];
        uint64_t age,remaining;
        if (!row_valid(r,p->now_ms,p->context_generation,s->evaluation_floor_ms))
            return OBS_SNAP_INVALID;
        for (j=0;j<i;++j)
            if (p->rows[j].association_key==r->association_key)
                return OBS_SNAP_INVALID;
        for (j=i;j && public_before(r,&p->rows[order[j-1u]]);--j)
            order[j]=order[j-1u];
        order[j]=i;
        age=p->now_ms-r->evaluation_ms;
        remaining=r->validity_ms-age;
        if (remaining<ttl)
            ttl=remaining;
        if (OBS_SNAPSHOT_TTL_MS-age<ttl)
            ttl=OBS_SNAPSHOT_TTL_MS-age;
    }
    s->snapshot.instance=s->instance;
    s->snapshot.generation=s->generation;
    s->snapshot.context_generation=p->context_generation;
    s->snapshot.published_ms=p->now_ms;
    s->snapshot.validity_ms=ttl;
    s->snapshot.count=p->count;
    for (i=0;i<p->count;++i)
        s->snapshot.rows[i]=project(&p->rows[order[i]],i+1u);
    s->snapshot.ready=true;
    return OBS_SNAP_OK;
}

enum obs_snapshot_status obs_snapshot_read(const struct obs_snapshot_store *s,
    const struct obs_page_request *q,uint64_t now,bool authorized,struct obs_page *out)
{
    const struct obs_snapshot *v;
    unsigned int limit,n;
    if (!out)
        return OBS_SNAP_INVALID;
    memset(out,0,sizeof(*out));
    if (!authorized)
        return OBS_SNAP_DENIED;
    if (!s || !q || !s->instance)
        return OBS_SNAP_INVALID;
    limit=q->limit_present?q->limit:OBS_PAGE_DEFAULT;
    if (!limit || limit>OBS_SNAPSHOT_ROWS || (!q->limit_present && q->limit) ||
        (q->cursor_present ? (!q->instance || !q->generation || !q->offset) :
                             (q->instance || q->generation || q->offset)))
        return OBS_SNAP_INVALID;
    if (s->clock_blocked || now<s->last_now)
        return OBS_SNAP_CLOCK;
    v=&s->snapshot;
    if (q->cursor_present && (q->instance!=s->instance || q->generation!=s->generation))
        return OBS_SNAP_RETRY;
    if (!v->ready)
        return OBS_SNAP_UNAVAILABLE;
    if (now-v->published_ms>=v->validity_ms)
        return OBS_SNAP_EXPIRED;
    if (v->count>OBS_SNAPSHOT_ROWS || (q->cursor_present && q->offset>=v->count))
        return OBS_SNAP_INVALID;
    n=v->count-q->offset;
    if (n>limit)
        n=limit;
    out->schema_version=OBS_SCHEMA_VERSION;
    out->algorithm_version=OBS_ALGORITHM_VERSION;
    out->instance=v->instance; out->generation=v->generation;
    out->published_ms=v->published_ms; out->validity_ms=v->validity_ms;
    out->total=v->count; out->count=n;
    out->more=q->offset+n<v->count;
    out->next_offset=out->more?q->offset+n:0;
    out->observation_only=true;
    for (unsigned int i=0;i<n;++i)
        out->rows[i]=v->rows[q->offset+i];
    return OBS_SNAP_OK;
}
