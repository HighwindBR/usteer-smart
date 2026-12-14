/* SPDX-License-Identifier: GPL-2.0-only */
#include "history.h"
#include <string.h>

typedef char history_budget_check[(sizeof(struct obs_history) <= OBS_HISTORY_BUDGET) ? 1 : -1];

static bool same_ap(struct obs_ap a, struct obs_ap b)
{
    return a.id == b.id && a.generation == b.generation &&
        a.frequency_mhz == b.frequency_mhz;
}

static bool ap_present(struct obs_ap ap)
{
    return ap.id && ap.generation && ap.frequency_mhz;
}

static bool association_valid(const struct obs_context *c)
{
    return c->session && c->client && c->lifecycle && c->epoch &&
        c->settled && c->associated && c->local_scope && ap_present(c->receiver);
}

static bool key_valid(const struct obs_history_key *k)
{
    return association_valid(&k->context) && ap_present(k->context.target) &&
        k->source >= OBS_UPLINK_EVENT && k->source <= OBS_DOWNLINK_LINK;
}

static bool ap_conflict(struct obs_ap a, struct obs_ap b)
{
    return ap_present(a) && ap_present(b) && a.id == b.id && !same_ap(a, b);
}

/* Current context is supplied by the trusted internal producer. A changed
 * association or reused AP ID without a generation boundary is ambiguous.
 * Different sources and targets within the same association remain distinct. */
static bool context_conflict(const struct obs_context *old,
                             const struct obs_context *current)
{
    if (old->client == current->client &&
        (!association_valid(current) || old->lifecycle != current->lifecycle ||
         old->epoch != current->epoch || !same_ap(old->receiver, current->receiver)))
        return true;
    if (!association_valid(current))
        return false;
    return ap_conflict(old->receiver, current->receiver) ||
        ap_conflict(old->target, current->receiver) ||
        ap_conflict(old->receiver, current->target) ||
        ap_conflict(old->target, current->target);
}

static bool key_equal(const struct obs_history_key *a,
                      const struct obs_history_key *b)
{
    const struct obs_context *x = &a->context, *y = &b->context;
    return x->session == y->session && x->client == y->client &&
        x->lifecycle == y->lifecycle && x->epoch == y->epoch &&
        same_ap(x->receiver, y->receiver) && same_ap(x->target, y->target) &&
        a->source == b->source;
}

static uint64_t inc(uint64_t x)
{
    return x == UINT64_MAX ? x : x + 1u;
}

enum obs_history_status obs_history_begin(struct obs_history *h,
    uint64_t session, uint64_t generation, uint64_t now)
{
    if (!h || !session || !generation || generation <= h->generation)
        return OBS_H_GENERATION;
    if (h->session == session && (h->clock_blocked || now < h->last_now)) {
        memset(h->slots, 0, sizeof(h->slots));
        h->used = 0;
        h->clock_blocked = true;
        return OBS_H_CLOCK;
    }
    memset(h, 0, sizeof(*h));
    h->session = session;
    h->generation = generation;
    h->last_now = now;
    return OBS_H_OK;
}

static enum obs_history_status validate_generation(const struct obs_history *h,
    uint64_t generation, uint64_t session, uint64_t now)
{
    if (!h || !generation || generation != h->generation || session != h->session)
        return OBS_H_GENERATION;
    if (h->clock_blocked || now < h->last_now)
        return OBS_H_CLOCK;
    if (h->context_blocked)
        return OBS_H_GENERATION;
    return OBS_H_OK;
}

static enum obs_history_status validate(const struct obs_history *h,
    uint64_t generation, const struct obs_history_key *key, uint64_t now)
{
    enum obs_history_status status;
    if (!key)
        return OBS_H_INVALID;
    status = validate_generation(h, generation, key->context.session, now);
    if (status != OBS_H_OK)
        return status;
    return key_valid(key) ? OBS_H_OK : OBS_H_INVALID;
}

static void invalidate_window(struct obs_history_slot *s,
    enum obs_history_fault fault, uint32_t reasons)
{
    s->collection_valid = false;
    s->capture_accepted = false;
    s->count = 0;
    s->fault = fault;
    s->last_reasons = reasons;
}

static bool point_fresh(const struct obs_history_point *p, uint64_t now)
{
    return now >= p->rf_ms && now - p->rf_ms < p->ttl_ms;
}

/* Only the contiguous fresh suffix is eligible. Expired intervening
 * observations cannot be skipped to manufacture continuous evidence. */
static unsigned int fresh_start(const struct obs_history_slot *s, uint64_t now)
{
    unsigned int first = s->count;
    while (first && point_fresh(&s->points[first - 1u], now))
        --first;
    return first;
}

enum obs_history_status obs_history_ingest(struct obs_history *h,
    uint64_t generation, uint64_t capture_id, const struct obs_input *in)
{
    struct obs_history_key key;
    struct obs_history_slot *s = 0;
    struct obs_normalized n;
    enum obs_history_status status;
    unsigned int i;
    bool repeat_rf = false;
    if (!h || !in)
        return OBS_H_INVALID;
    key = (struct obs_history_key){ .context = in->current, .source = in->source };
    status = validate_generation(h, generation, key.context.session, in->now_ms);
    if (status == OBS_H_CLOCK && h && !h->clock_blocked) {
        memset(h->slots, 0, sizeof(h->slots));
        h->used = 0;
        h->clock_blocked = true;
    }
    if (status != OBS_H_OK)
        return status;
    h->last_now = in->now_ms;
    for (i = 0; i < h->used; ++i) {
        if (context_conflict(&h->slots[i].key.context, &key.context)) {
            memset(h->slots, 0, sizeof(h->slots));
            h->used = 0;
            h->context_blocked = true;
            return OBS_H_GENERATION;
        }
        if (key_equal(&h->slots[i].key, &key))
            s = &h->slots[i];
    }
    if (!capture_id || !key_valid(&key))
        return OBS_H_INVALID;
    n = obs_normalize(in);
    if (!s) {
        if (!n.descriptive)
            return OBS_H_INVALID;
        if (h->used == OBS_HISTORY_SLOTS) {
            h->rejected_capacity = inc(h->rejected_capacity);
            return OBS_H_FULL;
        }
        s = &h->slots[h->used++];
        s->used = true;
        s->key = key;
    }
    if (capture_id == s->capture_high) {
        /* An already rejected token cannot resurrect evidence. A repeated
         * accepted token must still describe exactly the same collection. */
        if (s->capture_accepted &&
            (!n.descriptive || in->collected_ms != s->collected_ms ||
             in->collection_ttl_ms != s->collection_ttl_ms ||
             n.signal_dbm_x2 != s->collected_signal_x2 ||
             n.rf_id != s->capture_rf_id ||
             n.rsni_present != s->capture_rsni_present ||
             (n.rsni_present && n.rsni != s->capture_rsni) ||
             (n.independent_rf && (in->rf_ms != s->capture_rf_ms ||
                in->rf_ttl_ms != s->capture_rf_ttl_ms)))) {
            invalidate_window(s, OBS_H_FAULT_CAPTURE_CONFLICT, n.reasons);
            return OBS_H_INVALID;
        }
        return OBS_H_DUPLICATE;
    }
    if (capture_id < s->capture_high)
        return OBS_H_OUT_OF_ORDER;
    s->capture_high = capture_id;
    s->capture_accepted = false;
    if (!n.descriptive) {
        invalidate_window(s, OBS_H_FAULT_NORMALIZATION, n.reasons);
        return OBS_H_INVALID;
    }
    if (s->collection_total && in->collected_ms < s->collected_ms) {
        invalidate_window(s, OBS_H_FAULT_COLLECTION_ORDER, n.reasons);
        return OBS_H_INVALID;
    }
    /* Validate RF identity before crediting a new collection. An exact
     * repeat may describe a real new capture but cannot extend RF TTL/span.
     * An older RF identity is ignored; the last accepted evidence remains. */
    if (n.independent_rf && s->rf_seen) {
        if (n.rf_id == s->rf_high) {
            if (in->rf_ms != s->rf_time_high ||
                n.signal_dbm_x2 != s->rf_signal_high ||
                (n.rsni_present && n.rsni != s->rf_rsni_high)) {
                invalidate_window(s, OBS_H_FAULT_RF_CONFLICT, n.reasons);
                return OBS_H_INVALID;
            }
            repeat_rf = true;
        } else if (n.rf_id < s->rf_high || in->rf_ms <= s->rf_time_high) {
            return OBS_H_OUT_OF_ORDER;
        }
    }
    s->fault = OBS_H_FAULT_NONE;
    s->last_reasons = n.reasons;
    s->collection_valid = true;
    s->capture_accepted = true;
    s->capture_rf_id = n.rf_id;
    s->capture_rf_ms = n.independent_rf ? in->rf_ms : 0;
    s->capture_rf_ttl_ms = n.independent_rf ? in->rf_ttl_ms : 0;
    s->capture_rsni_present = n.rsni_present;
    s->capture_rsni = n.rsni_present ? n.rsni : 0;
    s->collected_ms = in->collected_ms;
    s->collection_ttl_ms = in->collection_ttl_ms;
    s->collected_signal_x2 = n.signal_dbm_x2;
    s->collection_total = inc(s->collection_total);
    if (!n.independent_rf)
        return OBS_H_COLLECTION_ONLY;
    if (repeat_rf)
        return OBS_H_DUPLICATE;
    if (s->rf_seen) {
        if (in->rf_ms - s->rf_time_high > OBS_HISTORY_MAX_GAP_MS ||
            fresh_start(s, in->now_ms) == s->count)
            s->count = 0;
    }
    if (s->count == OBS_HISTORY_POINTS) {
        memmove(s->points, s->points + 1,
                (OBS_HISTORY_POINTS - 1u) * sizeof(s->points[0]));
        --s->count;
    }
    s->points[s->count++] = (struct obs_history_point) {
        .rf_ms = in->rf_ms,
        .ttl_ms = in->rf_ttl_ms < OBS_HISTORY_WINDOW_MS ?
                  in->rf_ttl_ms : OBS_HISTORY_WINDOW_MS,
        .signal_x2 = n.signal_dbm_x2
    };
    s->rf_seen = true;
    s->rf_high = n.rf_id;
    s->rf_time_high = in->rf_ms;
    s->rf_signal_high = n.signal_dbm_x2;
    s->rf_rsni_high = n.rsni_present ? n.rsni : 0;
    s->rf_total = inc(s->rf_total);
    return OBS_H_OK;
}

enum obs_history_status obs_history_read(const struct obs_history *h,
    uint64_t generation, const struct obs_history_key *key, uint64_t now,
    struct obs_history_summary *out)
{
    const struct obs_history_slot *s = 0;
    int32_t sorted[OBS_HISTORY_POINTS];
    unsigned int i, j, first, count;
    enum obs_history_status status;
    if (!out)
        return OBS_H_INVALID;
    *out = (struct obs_history_summary){0};
    status = validate(h, generation, key, now);
    if (status != OBS_H_OK)
        return status;
    for (i = 0; i < h->used; ++i)
        if (key_equal(&h->slots[i].key, key)) {
            s = &h->slots[i];
            break;
        }
    if (!s)
        return OBS_H_NOT_FOUND;
    out->collection_total = s->collection_total;
    out->rf_total = s->rf_total;
    out->last_reasons = s->last_reasons;
    out->fault = s->fault;
    if (s->collection_valid && now >= s->collected_ms) {
        out->collection_age_ms = now - s->collected_ms;
        out->collection_fresh = out->collection_age_ms < s->collection_ttl_ms;
        if (out->collection_fresh) {
            out->collected_signal_x2 = s->collected_signal_x2;
            out->collection_validity_ms=s->collection_ttl_ms-out->collection_age_ms;
        }
    }
    first = fresh_start(s, now);
    count = s->count - first;
    out->rf_count = count;
    if (!count)
        return OBS_H_OK;
    out->median_known = true;
    out->newest_rf_id = s->rf_high;
    out->newest_rf_age_ms = now - s->points[s->count - 1u].rf_ms;
    out->span_ms = s->points[s->count - 1u].rf_ms - s->points[first].rf_ms;
    for (i = 0; i < count; ++i) {
        const struct obs_history_point *p=&s->points[first+i];
        uint64_t remaining=p->ttl_ms-(now-p->rf_ms);
        if(!i || remaining<out->window_validity_ms)
            out->window_validity_ms=remaining;
        int32_t v = p->signal_x2;
        if (i) {
            uint64_t gap = s->points[first+i].rf_ms - s->points[first+i-1u].rf_ms;
            if (gap > out->max_gap_ms)
                out->max_gap_ms = gap;
        }
        for (j = i; j && sorted[j-1u] > v; --j)
            sorted[j] = sorted[j-1u];
        sorted[j] = v;
    }
    /* x4 preserves an even-window median without rounding a half-dBm. */
    out->median_x4 = sorted[(count-1u)/2u] + sorted[count/2u];
    if (count >= 2u) {
        out->range_known = true;
        out->range_x2 = sorted[count-1u] - sorted[0];
    }
    if (count >= 3u && out->span_ms >= OBS_HISTORY_MIN_SPAN_MS &&
        out->max_gap_ms <= OBS_HISTORY_MAX_GAP_MS) {
        out->trend_known = true;
        out->delta_x2 = s->points[s->count-1u].signal_x2 - s->points[first].signal_x2;
    }
    return OBS_H_OK;
}
