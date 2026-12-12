/* SPDX-License-Identifier: GPL-2.0-only */
#include "normalize.h"

bool obs_frequency_supported(uint32_t f)
{
    return (f >= 2412u && f <= 2472u && (f - 2412u) % 5u == 0u) ||
           f == 2484u ||
           (f >= 5180u && f <= 5320u && (f - 5180u) % 20u == 0u) ||
           (f >= 5500u && f <= 5700u && (f - 5500u) % 20u == 0u) ||
           (f >= 5745u && f <= 5825u && (f - 5745u) % 20u == 0u);
}

static bool same_ap(struct obs_ap a, struct obs_ap b)
{
    return a.id && a.generation && a.id == b.id &&
           a.generation == b.generation && a.frequency_mhz == b.frequency_mhz;
}

static bool same_context(const struct obs_context *a, const struct obs_context *b)
{
    return a->session && a->client && a->lifecycle && a->epoch &&
           a->session == b->session && a->client == b->client &&
           a->lifecycle == b->lifecycle && a->epoch == b->epoch &&
           a->settled && b->settled && a->associated && b->associated &&
           a->local_scope && b->local_scope &&
           same_ap(a->receiver, b->receiver) && same_ap(a->target, b->target);
}

static enum obs_age age(bool present, uint64_t now, uint64_t then,
                        uint64_t ttl, uint64_t *elapsed)
{
    if (!present)
        return OBS_AGE_UNKNOWN;
    if (!ttl || then > now)
        return OBS_AGE_INVALID;
    *elapsed = now - then;
    return *elapsed < ttl ? OBS_AGE_FRESH : OBS_AGE_STALE;
}

struct obs_normalized obs_normalize(const struct obs_input *in)
{
    struct obs_normalized o = {0};
    bool uplink, downlink;
    if (!in || !in->present) {
        o.reasons = OBS_MISSING;
        return o;
    }
    o.source = in->source;
    o.report_quality_flags = in->report_quality_flags;
    o.rcpi = in->rcpi;
    o.rsni = in->rsni;
    o.rcpi_present = in->rcpi_present;
    o.rsni_present = in->rsni_present;
    uplink = in->source == OBS_UPLINK_EVENT || in->source == OBS_UPLINK_AVG;
    downlink = in->source == OBS_DOWNLINK_BEACON || in->source == OBS_DOWNLINK_LINK;
    if (!uplink && !downlink)
        o.reasons |= OBS_SOURCE;
    if (!same_context(&in->observed, &in->current))
        o.reasons |= OBS_CONTEXT;
    if (!obs_frequency_supported(in->observed.receiver.frequency_mhz) ||
        !obs_frequency_supported(in->observed.target.frequency_mhz))
        o.reasons |= OBS_FREQUENCY;
    if ((uplink || in->source == OBS_DOWNLINK_LINK) &&
        !same_ap(in->observed.receiver, in->observed.target))
        o.reasons |= OBS_CONTEXT;
    /* Same AP identifier with contradictory generation/frequency is invalid
     * even for a Beacon target. */
    if (in->observed.receiver.id == in->observed.target.id &&
        !same_ap(in->observed.receiver, in->observed.target))
        o.reasons |= OBS_CONTEXT;
    o.collection_age = age(in->collection_time_present, in->now_ms,
                           in->collected_ms, in->collection_ttl_ms,
                           &o.collection_age_ms);
    if (o.collection_age != OBS_AGE_FRESH)
        o.reasons |= OBS_COLLECTION;
    if (uplink) {
        /* Conservative first-gate domain, not a universal radio specification. */
        if (!in->signal_present || in->uplink_dbm < -127 || in->uplink_dbm >= 0)
            o.reasons |= OBS_SIGNAL;
        else {
            o.signal_known = true;
            o.signal_dbm_x2 = in->uplink_dbm * 2;
        }
        if (in->rcpi_present || in->rsni_present || in->compatible_report ||
            in->report_quality_flags)
            o.reasons |= OBS_SOURCE;
    } else if (downlink) {
        if (!in->rcpi_present || in->rcpi > 220u)
            o.reasons |= OBS_SIGNAL;
        else if (!in->rcpi || in->rcpi == 220u)
            o.reasons |= OBS_RCPI_CENSORED;
        else {
            o.signal_known = true;
            o.signal_dbm_x2 = (int32_t)in->rcpi - 220;
        }
        if (!in->rsni_present || !in->rsni || in->rsni >= 254u)
            o.reasons |= OBS_RSNI_LIMITED;
        if (!in->compatible_report || in->report_quality_flags)
            o.reasons |= OBS_REPORT_LIMITED;
        if (in->signal_present)
            o.reasons |= OBS_SOURCE;
    }
    if (in->possible_repeat)
        o.reasons |= OBS_REPEAT;
    if (!in->replay_verified) {
        if (in->rf_time_present || in->rf_id) {
            o.rf_age = OBS_AGE_INVALID;
            o.reasons |= OBS_RF_INVALID;
        } else {
            o.reasons |= OBS_RF_UNKNOWN;
        }
    } else if (!in->rf_id || !in->rf_time_present ||
               !in->collection_time_present || in->rf_ms > in->collected_ms) {
        o.rf_age = OBS_AGE_INVALID;
        o.reasons |= OBS_RF_INVALID;
    } else {
        o.rf_age = age(true, in->now_ms, in->rf_ms, in->rf_ttl_ms, &o.rf_age_ms);
        if (o.rf_age == OBS_AGE_STALE)
            o.reasons |= OBS_RF_STALE;
        else if (o.rf_age != OBS_AGE_FRESH)
            o.reasons |= OBS_RF_INVALID;
    }
    /* Raw numeric evidence remains visible but only a fresh, coherent
     * collection with no quality limitations may describe current context.
     * Unknown RF age is allowed for description, never for RF inference. */
    o.descriptive = o.signal_known && !(o.reasons & ~(uint32_t)OBS_RF_UNKNOWN);
    o.independent_rf = o.signal_known && o.rf_age == OBS_AGE_FRESH && !o.reasons;
    if (o.independent_rf)
        o.rf_id = in->rf_id;
    return o;
}
