/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_OBSERVER_HISTORY_H
#define USTEER_OBSERVER_HISTORY_H
#include "normalize.h"

#define OBS_HISTORY_SLOTS 128u
#define OBS_HISTORY_POINTS 8u
#define OBS_HISTORY_WINDOW_MS UINT64_C(30000)
#define OBS_HISTORY_MAX_GAP_MS UINT64_C(10000)
#define OBS_HISTORY_MIN_SPAN_MS UINT64_C(2000)
#define OBS_HISTORY_BUDGET (64u * 1024u)

/* Offline contract: a slot is one direction/source/receiver/target stream
 * within an association, not necessarily a distinct physical client.
 * Caller supplies authoritative settled current context and generation.
 * Generation MUST advance before any lifecycle/topology/scope/config reset.
 * For this first gate reset is global and conservative; no implicit eviction.
 * A detected contradictory current association or AP context blocks that
 * generation, even if the caller forgot to advance it. No live RF IDs yet.
 * Capture and verified synthetic RF IDs are strictly increasing per stream.
 * Neither a timestamp nor a poll count constitutes an RF ID. */
struct obs_history_key {
    struct obs_context context;
    enum obs_source source;
};
struct obs_history_point {
    uint64_t rf_ms, ttl_ms;
    int32_t signal_x2;
};
enum obs_history_fault {
    OBS_H_FAULT_NONE, OBS_H_FAULT_NORMALIZATION,
    OBS_H_FAULT_COLLECTION_ORDER, OBS_H_FAULT_RF_CONFLICT,
    OBS_H_FAULT_CAPTURE_CONFLICT
};
struct obs_history_slot {
    struct obs_history_key key;
    struct obs_history_point points[OBS_HISTORY_POINTS];
    uint64_t capture_high, rf_high, rf_time_high;
    uint64_t capture_rf_id, capture_rf_ms, capture_rf_ttl_ms;
    uint64_t collected_ms, collection_ttl_ms;
    uint64_t collection_total, rf_total;
    uint32_t last_reasons;
    enum obs_history_fault fault;
    int32_t collected_signal_x2, rf_signal_high;
    uint16_t rf_rsni_high, capture_rsni;
    unsigned int count;
    bool used, collection_valid, rf_seen, capture_accepted, capture_rsni_present;
};
struct obs_history {
    struct obs_history_slot slots[OBS_HISTORY_SLOTS];
    uint64_t session, generation, last_now, rejected_capacity;
    unsigned int used;
    bool clock_blocked, context_blocked;
};
enum obs_history_status {
    OBS_H_OK, OBS_H_COLLECTION_ONLY, OBS_H_DUPLICATE, OBS_H_OUT_OF_ORDER,
    OBS_H_INVALID, OBS_H_GENERATION, OBS_H_CLOCK, OBS_H_FULL,
    OBS_H_NOT_FOUND
};
struct obs_history_summary {
    uint64_t collection_total, rf_total, collection_age_ms;
    /* Remaining lifetime of the current fresh collection and every point
     * in the contiguous fresh suffix; zero when unavailable. */
    uint64_t collection_validity_ms, window_validity_ms;
    uint64_t span_ms, max_gap_ms, newest_rf_age_ms, newest_rf_id;
    uint32_t last_reasons;
    enum obs_history_fault fault;
    unsigned int rf_count;
    int32_t collected_signal_x2, median_x4, range_x2, delta_x2;
    bool collection_fresh, median_known, range_known, trend_known;
};
/* Initialize zeroed store, then advance to a nonzero strictly newer
 * generation. A clock rollback requires a new session, not just generation.
 * No pointers retained, no heap, no wall clock. */
enum obs_history_status obs_history_begin(struct obs_history *h,
    uint64_t session, uint64_t generation, uint64_t now);
enum obs_history_status obs_history_ingest(struct obs_history *h,
    uint64_t generation, uint64_t capture_id, const struct obs_input *in);
enum obs_history_status obs_history_read(const struct obs_history *h,
    uint64_t generation, const struct obs_history_key *key, uint64_t now,
    struct obs_history_summary *out);
#endif
