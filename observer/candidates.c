/* SPDX-License-Identifier: GPL-2.0-only */
#include "candidates.h"

static bool same_ap(struct obs_ap a, struct obs_ap b)
{
    return a.id == b.id && a.generation == b.generation &&
        a.frequency_mhz == b.frequency_mhz;
}

static bool conflicting_ap(struct obs_ap a, struct obs_ap b)
{
    return a.id && a.id==b.id && !same_ap(a,b);
}

static bool fresh(uint64_t now, uint64_t then, uint64_t ttl, uint64_t cap)
{
    return ttl && now >= then && now-then < ttl && now-then < cap;
}

/* A zero remaining lifetime is already unavailable and cannot become
 * fresh by passage of monotonic time alone. No deadline addition/overflow. */
static void cap_remaining(uint64_t *ttl,uint64_t remaining)
{
    if(remaining && remaining<*ttl) *ttl=remaining;
}
static uint64_t remaining(uint64_t now,uint64_t then,uint64_t ttl,uint64_t cap)
{
    if(!fresh(now,then,ttl,cap)) return 0;
    return (ttl<cap?ttl:cap)-(now-then);
}
static void cap_history(uint64_t *ttl,const struct obs_history_summary *s)
{
    cap_remaining(ttl,s->collection_validity_ms);
    cap_remaining(ttl,s->window_validity_ms);
}
static bool fact_valid(enum obs_fact fact)
{
    return fact == OBS_FACT_NO || fact == OBS_FACT_YES ||
        fact == OBS_FACT_UNKNOWN;
}

static bool valid_current(const struct obs_history *h,
                          const struct obs_inventory *v)
{
    const struct obs_context *c = &v->current;
    return h && v->generation && h->generation == v->generation &&
        !h->clock_blocked && !h->context_blocked && h->used<=OBS_HISTORY_SLOTS &&
        v->now_ms >= h->last_now &&
        c->session && c->session == h->session && c->client && c->lifecycle &&
        c->epoch && c->settled && c->associated && c->local_scope &&
        c->receiver.id && c->receiver.generation &&
        obs_frequency_supported(c->receiver.frequency_mhz) &&
        same_ap(c->receiver,c->target) && v->scope_id;
}

/* No evidence is needed to exclude a genuinely incompatible candidate,
 * but identity contradictions must never be hidden behind exclusions or
 * a supposedly empty inventory. Scan only the fixed-size history store.
 * Unknown/never-observed identity is still a producer contract. */
static uint32_t identity_conflicts(const struct obs_history *h,
                                  const struct obs_inventory *v)
{
    const struct obs_context *current=&v->current;
    uint32_t reasons=0;
    for (unsigned int i=0;i<h->used;++i) {
        const struct obs_context *old=&h->slots[i].key.context;
        if (old->client==current->client &&
            (old->session!=current->session || old->lifecycle!=current->lifecycle ||
             old->epoch!=current->epoch || !same_ap(old->receiver,current->receiver)))
            reasons|=OBS_CMP_CONTEXT;
        if (conflicting_ap(old->receiver,current->receiver) ||
            conflicting_ap(old->target,current->receiver))
            reasons|=OBS_CMP_IDENTITY;
        for (unsigned int j=0;j<v->count;++j) {
            struct obs_ap ap=v->rows[j].ap;
            if (conflicting_ap(old->receiver,ap) || conflicting_ap(old->target,ap))
                reasons|=OBS_CMP_IDENTITY;
        }
    }
    return reasons;
}

static bool read_rf(const struct obs_history *h, const struct obs_inventory *v,
                    struct obs_ap target, struct obs_history_summary *s)
{
    struct obs_history_key key = { .context=v->current, .source=OBS_DOWNLINK_BEACON };
    key.context.target = target;
    return obs_history_read(h,v->generation,&key,v->now_ms,s)==OBS_H_OK &&
        s->collection_fresh && s->fault==OBS_H_FAULT_NONE &&
        !s->last_reasons && s->median_known && s->rf_count &&
        s->rf_count<=OBS_HISTORY_POINTS;
}

static uint64_t distance(uint64_t a, uint64_t b)
{
    return a>=b ? a-b : b-a;
}

static bool comparable_windows(const struct obs_history_summary *a,
                               const struct obs_history_summary *b)
{
    return a->rf_count==b->rf_count &&
        distance(a->newest_rf_age_ms,b->newest_rf_age_ms)<=OBS_COMPARE_SKEW_MS &&
        distance(a->newest_rf_age_ms+a->span_ms,
                 b->newest_rf_age_ms+b->span_ms)<=OBS_COMPARE_SKEW_MS;
}

static struct obs_candidate_result compare_one(const struct obs_history *h,
    const struct obs_inventory *v, const struct obs_candidate *c,
    bool ref_valid, const struct obs_history_summary *ref,uint64_t *ttl)
{
    struct obs_candidate_result o={ .ap=c->ap };
    struct obs_history_summary target;
    const struct obs_capacity *cap=&c->capacity;
    if (!obs_frequency_supported(c->ap.frequency_mhz)) {
        o.reasons=OBS_CMP_FREQUENCY;
        return o;
    }
    if (!fact_valid(c->local) || !fact_valid(c->capable)) {
        o.reasons=OBS_CMP_SCOPE|OBS_CMP_CAPABILITY;
        return o;
    }
    if (c->local==OBS_FACT_NO ||
        (c->local==OBS_FACT_YES && c->scope_id && c->scope_id!=v->scope_id)) {
        o.status=OBS_CAND_EXCLUDED;
        o.reasons=OBS_CMP_SCOPE;
        return o;
    }
    if (c->local!=OBS_FACT_YES || !c->scope_id) {
        o.reasons=OBS_CMP_SCOPE;
        return o;
    }
    if (c->capable==OBS_FACT_NO) {
        o.status=OBS_CAND_EXCLUDED;
        o.reasons=OBS_CMP_CAPABILITY;
        return o;
    }
    if (c->capable!=OBS_FACT_YES) {
        o.reasons=OBS_CMP_CAPABILITY;
        return o;
    }
    if (cap->source!=OBS_CAP_BOUND_REPLAY ||
        !same_ap(cap->ap,c->ap) || cap->generation!=v->generation ||
        cap->scope_id!=c->scope_id || !cap->count_known || !cap->busy_known ||
        cap->observed_ms>v->captured_ms ||
        !fresh(v->now_ms,cap->observed_ms,cap->ttl_ms,OBS_CAPACITY_MAX_AGE_MS) ||
        !cap->admission_limit || cap->busy_permille>1000u) {
        o.reasons=OBS_CMP_CAPACITY;
        return o;
    }
    cap_remaining(ttl,remaining(v->now_ms,cap->observed_ms,cap->ttl_ms,OBS_CAPACITY_MAX_AGE_MS));
    if (cap->associated>=cap->admission_limit ||
        cap->busy_permille>=OBS_BUSY_LIMIT_PERMILLE) {
        o.status=OBS_CAND_EXCLUDED;
        o.reasons=(cap->associated>=cap->admission_limit ? OBS_CMP_CAPACITY : 0u) |
                  (cap->busy_permille>=OBS_BUSY_LIMIT_PERMILLE ? OBS_CMP_BUSY : 0u);
        return o;
    }
    if (!v->comparison_domain || c->comparison_domain!=v->comparison_domain) {
        o.reasons=OBS_CMP_DOMAIN;
        return o;
    }
    if (!ref_valid)
        o.reasons|=OBS_CMP_REFERENCE_RF;
    if (!read_rf(h,v,c->ap,&target))
        o.reasons|=OBS_CMP_TARGET_RF;
    cap_history(ttl,&target);
    if (o.reasons)
        return o;
    if (!comparable_windows(ref,&target)) {
        o.reasons=OBS_CMP_WINDOW;
        return o;
    }
    o.status=OBS_CAND_COMPARABLE;
    o.reference_median_x4=ref->median_x4;
    o.target_median_x4=target.median_x4;
    o.delta_x4=target.median_x4-ref->median_x4;
    o.rf_count=target.rf_count;
    o.reference=*ref;
    o.target=target;
    return o;
}

struct obs_comparison obs_compare_candidates(const struct obs_history *h,
    const struct obs_inventory *v)
{
    struct obs_comparison o={0};
    struct obs_history_summary ref={0};
    unsigned int i,j,order[OBS_CANDIDATE_MAX];
    bool ref_valid;
    if (!v || !valid_current(h,v)) {
        o.reasons=OBS_CMP_CONTEXT;
        return o;
    }
    if (v->count>OBS_CANDIDATE_MAX) {
        o.reasons=OBS_CMP_COVERAGE;
        return o;
    }
    if (!fresh(v->now_ms,v->captured_ms,v->ttl_ms,OBS_INVENTORY_MAX_AGE_MS)) {
        o.reasons=OBS_CMP_INVENTORY_AGE;
        return o;
    }
    o.validity_ms=remaining(v->now_ms,v->captured_ms,v->ttl_ms,OBS_INVENTORY_MAX_AGE_MS);
    if (!v->complete)
        o.reasons|=OBS_CMP_COVERAGE;
    if (h->rejected_capacity)
        o.reasons|=OBS_CMP_HISTORY_FULL;
    /* Reject ambiguous inventories before reading history. */
    for (i=0;i<v->count;++i) {
        struct obs_ap a=v->rows[i].ap;
        if (!a.id || !a.generation || a.id==v->current.receiver.id) {
            o.reasons|=OBS_CMP_IDENTITY;
            return o;
        }
        for (j=0;j<i;++j)
            if (v->rows[j].ap.id==a.id) {
                o.reasons|=OBS_CMP_IDENTITY;
                return o;
            }
        for (j=i;j && v->rows[order[j-1u]].ap.id>a.id;--j)
            order[j]=order[j-1u];
        order[j]=i;
    }
    {
        uint32_t conflicts=identity_conflicts(h,v);
        if (conflicts) {
            o.reasons|=conflicts;
            return o;
        }
    }
    ref_valid=read_rf(h,v,v->current.receiver,&ref);
    cap_history(&o.validity_ms,&ref);
    o.count=v->count;
    for (i=0;i<v->count;++i) {
        struct obs_candidate_result c=compare_one(h,v,&v->rows[order[i]],ref_valid,&ref,&o.validity_ms);
        o.rows[i]=c;
        if (c.status==OBS_CAND_UNKNOWN) {
            ++o.unknown_count;
            o.reasons|=c.reasons;
        } else if (c.status==OBS_CAND_EXCLUDED) {
            ++o.excluded_count;
        } else {
            ++o.comparable_count;
            if (!o.best_id || c.delta_x4>o.best_delta_x4) {
                o.best_id=c.ap.id;
                o.best_delta_x4=c.delta_x4;
            }
        }
    }
    if (o.reasons || o.unknown_count) {
        o.best_id=0;
        o.best_delta_x4=0;
    } else if (o.comparable_count) {
        o.status=OBS_COMPARE_COMPARABLE;
    } else {
        o.status=OBS_COMPARE_NO_CANDIDATE;
    }
    return o;
}
