/* SPDX-License-Identifier: GPL-2.0-only */
#include "r24_input.h"
#include <string.h>

static void bind_capture(struct obs_input *in, const struct obs_r24_binding *b)
{
    if (!b)
        return;
    in->observed = b->captured;
    in->current = b->current;
    if (!b->capture_bound || b->captured_ms != in->collected_ms)
        in->observed.settled = false;
}

struct obs_normalized obs_r24_uplink(const struct usteer_uplink_sample *s,
    const struct obs_r24_binding *b, uint64_t now, uint64_t ttl)
{
    struct obs_input in = {0};
    if (!s || s->source == UPLINK_SOURCE_NONE)
        return obs_normalize(&in);
    in.present = in.collection_time_present = in.signal_present = true;
    in.now_ms = now;
    in.collection_ttl_ms = ttl;
    in.collected_ms = s->collected_ms;
    in.uplink_dbm = s->signal_dbm;
    switch (s->source) {
    case UPLINK_SOURCE_AP_EVENT: in.source = OBS_UPLINK_EVENT; break;
    case UPLINK_SOURCE_NL80211_AVG: in.source = OBS_UPLINK_AVG; break;
    default: in.source = OBS_SOURCE_UNKNOWN; break;
    }
    bind_capture(&in, b);
    /* No legacy signal projection, RF timestamp or independent RF ID. */
    return obs_normalize(&in);
}

struct obs_normalized obs_r24_downlink(const struct usteer_telemetry_sample *s,
    enum usteer_measurement_source source, const struct obs_r24_binding *b,
    uint64_t now, uint32_t ttl, bool quality_available, uint32_t quality_flags)
{
    struct obs_input in = {0};
    if (!s || !s->present)
        return obs_normalize(&in);
    in.present = in.collection_time_present = true;
    in.now_ms = now;
    in.collection_ttl_ms = ttl;
    /* Never refresh first reception from last_received_ms/repeat counters. */
    in.collected_ms = s->received_ms;
    in.rcpi_present = in.rsni_present = true;
    in.rcpi = s->rcpi;
    in.rsni = s->rsni;
    in.possible_repeat = s->possible_repeat;
    in.compatible_report = s->correlation.status == CORRELATION_COMPATIBLE;
    in.report_quality_flags = quality_flags;
    if (!quality_available)
        in.report_quality_flags |= QUALITY_SOURCE;
    switch (source) {
    case MEAS_SOURCE_BEACON: in.source = OBS_DOWNLINK_BEACON; break;
    case MEAS_SOURCE_LINK: in.source = OBS_DOWNLINK_LINK; break;
    default: in.source = OBS_SOURCE_UNKNOWN; break;
    }
    bind_capture(&in, b);
    if (!b || !s->receiver_connected_at_receive || s->association_invalidated ||
        s->receiver_context != in.observed.receiver.generation ||
        s->target_context != in.observed.target.generation ||
        s->association_epoch != in.observed.epoch ||
        s->receiver_freq <= 0 || s->freq <= 0 ||
        (uint32_t)s->receiver_freq != in.observed.receiver.frequency_mhz ||
        (uint32_t)s->freq != in.observed.target.frequency_mhz ||
        memcmp(s->receiver_bssid, b->receiver_bssid, 6) ||
        memcmp(s->target_bssid, b->target_bssid, 6))
        in.observed.settled = false;
    /* Retain r24 quality flags and independently recompute pure raw-report
     * checks. Real adapter must also supply telemetry_quality's context flag. */
    in.report_quality_flags |= usteer_quality_flags(s, source, now, ttl,
        in.current.associated && in.current.settled &&
        in.current.receiver.generation == s->receiver_context &&
        in.current.epoch == s->association_epoch &&
        s->receiver_freq > 0 &&
        in.current.receiver.frequency_mhz == (uint32_t)s->receiver_freq,
        in.current.target.generation == s->target_context &&
        s->freq > 0 && in.current.target.frequency_mhz == (uint32_t)s->freq);
    /* Correlation and reception timestamps never set replay_verified. */
    return obs_normalize(&in);
}
