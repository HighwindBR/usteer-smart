/* SPDX-License-Identifier: GPL-2.0-only */
#include "decision.h"

typedef char decision_budget_check[
    sizeof(struct obs_decision_state)*OBS_HISTORY_SLOTS<=OBS_DECISION_STATE_BUDGET ? 1 : -1];

static bool same_ap(struct obs_ap a,struct obs_ap b)
{
    return a.id==b.id && a.generation==b.generation && a.frequency_mhz==b.frequency_mhz;
}

static bool same_context(const struct obs_context *a,const struct obs_context *b)
{
    return a->session==b->session && a->client==b->client &&
        a->lifecycle==b->lifecycle && a->epoch==b->epoch &&
        same_ap(a->receiver,b->receiver) && same_ap(a->target,b->target) &&
        a->settled==b->settled && a->associated==b->associated &&
        a->local_scope==b->local_scope;
}

static void clear_progress(struct obs_decision_state *s)
{
    s->candidate=(struct obs_ap){0};
    s->ref_id=s->target_id=s->ref_total=s->target_total=0;
    s->ref_first=s->target_first=s->ref_last=s->target_last=0;
    s->pairs=0;
    s->qualified=false;
}

static struct obs_decision result(enum obs_decision_status status,
                                 enum obs_decision_reason reason)
{
    return (struct obs_decision){.status=status,.reason=reason};
}

static enum obs_decision_reason bind(struct obs_decision_state *s,
                                     const struct obs_inventory *v)
{
    if (!v->generation || !v->current.session ||
        (s->bound && v->generation<s->generation))
        return OBS_DEC_R_CONTEXT;
    if (s->bound && s->context.session==v->current.session &&
        (s->clock_blocked || v->now_ms<s->last_now)) {
        clear_progress(s);
        s->clock_blocked=true;
        return OBS_DEC_R_CLOCK;
    }
    if (!s->bound || v->generation>s->generation) {
        *s=(struct obs_decision_state){.context=v->current,.generation=v->generation,
            .scope_id=v->scope_id,.domain=v->comparison_domain,.last_now=v->now_ms,
            .bound=true};
        return OBS_DEC_R_SUSTAINED; /* internal success */
    }
    if (s->blocked || s->clock_blocked ||
        !same_context(&s->context,&v->current) || s->scope_id!=v->scope_id ||
        s->domain!=v->comparison_domain) {
        clear_progress(s);
        s->blocked=true;
        return OBS_DEC_R_CONTEXT;
    }
    s->last_now=v->now_ms;
    return OBS_DEC_R_SUSTAINED;
}

static bool temporal(const struct obs_history_summary *s)
{
    return s->rf_count>=3u && s->trend_known && s->range_known &&
        s->span_ms>=OBS_HISTORY_MIN_SPAN_MS &&
        s->max_gap_ms<=OBS_PAIR_GAP_MS && s->newest_rf_id &&
        s->newest_rf_age_ms<OBS_PAIR_GAP_MS;
}

static void start_pair(struct obs_decision_state *s,
    const struct obs_candidate_result *c,uint64_t rt,uint64_t tt)
{
    clear_progress(s);
    s->candidate=c->ap;
    s->ref_first=rt; s->target_first=tt;
    s->ref_last=rt; s->target_last=tt;
    s->ref_id=c->reference.newest_rf_id; s->target_id=c->target.newest_rf_id;
    s->ref_total=c->reference.rf_total; s->target_total=c->target.rf_total;
    s->pairs=1;
}

static struct obs_decision describe(const struct obs_decision_state *s,
    const struct obs_candidate_result *c,enum obs_decision_status status,
    enum obs_decision_reason reason)
{
    uint64_t r=s->ref_last-s->ref_first,t=s->target_last-s->target_first;
    return (struct obs_decision){.status=status,.reason=reason,
        .candidate_id=c->ap.id,.delta_x4=c->delta_x4,.pairs=s->pairs,
        .sustained_ms=r<t?r:t};
}

struct obs_decision obs_decide(struct obs_decision_state *s,
    const struct obs_history *h,const struct obs_inventory *v,bool enabled)
{
    struct obs_comparison comparison;
    struct obs_decision o;
    const struct obs_candidate_result *c=0;
    uint64_t rt,tt;
    enum obs_decision_reason binding;
    bool same,ref_advance,target_advance;
    if (!s)
        return result(OBS_DEC_INSUFFICIENT,OBS_DEC_R_CONTEXT);
    if (!v) {
        clear_progress(s);
        return result(OBS_DEC_INSUFFICIENT,OBS_DEC_R_CONTEXT);
    }
    binding=bind(s,v);
    if (binding!=OBS_DEC_R_SUSTAINED) {
        clear_progress(s);
        return result(OBS_DEC_INSUFFICIENT,binding);
    }
    if (!enabled) {
        clear_progress(s);
        return result(OBS_DEC_INSUFFICIENT,OBS_DEC_R_DISABLED);
    }
    comparison=obs_compare_candidates(h,v);
    if (comparison.status!=OBS_COMPARE_COMPARABLE) {
        clear_progress(s);
        o=result(comparison.status==OBS_COMPARE_NO_CANDIDATE ?
                 OBS_DEC_NO_CANDIDATE:OBS_DEC_INSUFFICIENT,
                 comparison.status==OBS_COMPARE_NO_CANDIDATE ?
                 OBS_DEC_R_NO_CANDIDATE:OBS_DEC_R_COMPARISON);
        o.comparison_reasons=comparison.reasons;
        return o;
    }
    for (unsigned int i=0;i<comparison.count;++i)
        if (comparison.rows[i].ap.id==comparison.best_id)
            c=&comparison.rows[i];
    if (!c) {
        clear_progress(s);
        o=result(OBS_DEC_INSUFFICIENT,OBS_DEC_R_COMPARISON);
        o.comparison_reasons=OBS_CMP_IDENTITY;
        return o;
    }
    same=s->pairs && same_ap(s->candidate,c->ap);
    if (!same)
        clear_progress(s);
    if (c->delta_x4 < (s->qualified?OBS_EXIT_X4:OBS_ENTER_X4)) {
        clear_progress(s);
        return describe(s,c,OBS_DEC_STAY,OBS_DEC_R_MARGIN);
    }
    if (!temporal(&c->reference) || !temporal(&c->target)) {
        clear_progress(s);
        return describe(s,c,OBS_DEC_OBSERVE,OBS_DEC_R_TEMPORAL);
    }
    if (c->reference.range_x2>OBS_RANGE_X2 || c->target.range_x2>OBS_RANGE_X2) {
        clear_progress(s);
        return describe(s,c,OBS_DEC_OBSERVE,OBS_DEC_R_VARIABILITY);
    }
    rt=v->now_ms-c->reference.newest_rf_age_ms;
    tt=v->now_ms-c->target.newest_rf_age_ms;
    if (!same) {
        start_pair(s,c,rt,tt);
        return describe(s,c,OBS_DEC_OBSERVE,OBS_DEC_R_DWELL);
    }
    ref_advance=c->reference.newest_rf_id>s->ref_id;
    target_advance=c->target.newest_rf_id>s->target_id;
    if (c->reference.newest_rf_id<s->ref_id || c->target.newest_rf_id<s->target_id ||
        (ref_advance ? rt<=s->ref_last : rt!=s->ref_last) ||
        (target_advance ? tt<=s->target_last : tt!=s->target_last)) {
        clear_progress(s);
        return result(OBS_DEC_INSUFFICIENT,OBS_DEC_R_DISCONTINUITY);
    }
    if (!ref_advance && !target_advance)
        return describe(s,c,s->qualified?OBS_DEC_WOULD_CONSIDER:OBS_DEC_OBSERVE,
                        OBS_DEC_R_REPEATED);
    /* Both streams must advance one accepted observation, and previous
     * accepted point must remain in the fresh contiguous suffix. */
    if ((ref_advance && (c->reference.rf_total<=s->ref_total ||
         c->reference.rf_total-s->ref_total!=1u || rt-s->ref_last>OBS_PAIR_GAP_MS ||
         rt-s->ref_last>c->reference.span_ms)) ||
        (target_advance && (c->target.rf_total<=s->target_total ||
         c->target.rf_total-s->target_total!=1u || tt-s->target_last>OBS_PAIR_GAP_MS ||
         tt-s->target_last>c->target.span_ms))) {
        clear_progress(s);
        /* A lost progression must qualify under the entry margin again;
         * the lower exit threshold is only for an uninterrupted qualified run. */
        if (c->delta_x4<OBS_ENTER_X4)
            return describe(s,c,OBS_DEC_STAY,OBS_DEC_R_MARGIN);
        start_pair(s,c,rt,tt);
        return describe(s,c,OBS_DEC_OBSERVE,OBS_DEC_R_DISCONTINUITY);
    }
    if (!ref_advance || !target_advance)
        return describe(s,c,OBS_DEC_OBSERVE,OBS_DEC_R_UNPAIRED);
    s->ref_id=c->reference.newest_rf_id; s->target_id=c->target.newest_rf_id;
    s->ref_total=c->reference.rf_total; s->target_total=c->target.rf_total;
    s->ref_last=rt; s->target_last=tt;
    if (s->pairs<OBS_PAIR_MIN)
        ++s->pairs;
    if (s->pairs>=OBS_PAIR_MIN && rt-s->ref_first>=OBS_DWELL_MS &&
        tt-s->target_first>=OBS_DWELL_MS)
        s->qualified=true;
    return describe(s,c,s->qualified?OBS_DEC_WOULD_CONSIDER:OBS_DEC_OBSERVE,
                    s->qualified?OBS_DEC_R_SUSTAINED:OBS_DEC_R_DWELL);
}

static bool dbm_valid(int32_t value)
{
    return value>=-127 && value<0;
}
enum obs_legacy_signal obs_legacy_signal_compare(const struct obs_legacy_signal_input *in)
{
    bool cur2,new2;
    if (!in || !in->signals_known ||
        !dbm_valid(in->current_dbm) || !dbm_valid(in->target_dbm) ||
        !obs_frequency_supported(in->current_freq) || !obs_frequency_supported(in->target_freq))
        return OBS_LEGACY_NOT_EVALUATED;
    cur2=in->current_freq<4000u; new2=in->target_freq<4000u;
    if (cur2!=new2) {
        if (!in->thresholds_known || !dbm_valid(in->current_band_min_dbm) ||
            !dbm_valid(in->target_band_min_dbm))
            return OBS_LEGACY_NOT_EVALUATED;
        if (!new2 && in->target_dbm>=in->target_band_min_dbm)
            return OBS_LEGACY_SIGNAL_AND_BAND;
        if (!cur2 && in->current_dbm>=in->current_band_min_dbm)
            return OBS_LEGACY_NO_PREFERENCE;
    }
    return in->diff_threshold &&
        (int64_t)in->target_dbm-in->current_dbm>(int64_t)in->diff_threshold ?
        OBS_LEGACY_SIGNAL:OBS_LEGACY_NO_PREFERENCE;
}
