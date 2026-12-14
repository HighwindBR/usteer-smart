/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_OBSERVER_CANDIDATES_H
#define USTEER_OBSERVER_CANDIDATES_H
#include "history.h"

#define OBS_CANDIDATE_MAX 8u
#define OBS_COMPARE_SKEW_MS UINT64_C(1000)
#define OBS_INVENTORY_MAX_AGE_MS UINT64_C(5000)
#define OBS_CAPACITY_MAX_AGE_MS UINT64_C(5000)
#define OBS_BUSY_LIMIT_PERMILLE 800u

/* Internal, synthetic replay first. All provenance is supplied by an
 * authoritative producer, not inferred from SSID, band or legacy signal.
 * No decision or action authorization is returned. */
enum obs_fact { OBS_FACT_UNKNOWN, OBS_FACT_NO, OBS_FACT_YES };
enum obs_capacity_source { OBS_CAP_UNKNOWN, OBS_CAP_BOUND_REPLAY };
struct obs_capacity {
    enum obs_capacity_source source;
    struct obs_ap ap;
    uint64_t generation, scope_id, observed_ms, ttl_ms;
    uint32_t associated, admission_limit, busy_permille;
    bool count_known, busy_known;
};
struct obs_candidate {
    struct obs_ap ap;
    uint64_t scope_id, comparison_domain;
    enum obs_fact local, capable;
    struct obs_capacity capacity;
};
struct obs_inventory {
    struct obs_context current;
    uint64_t generation, now_ms, captured_ms, ttl_ms;
    uint64_t scope_id, comparison_domain;
    bool complete;
    unsigned int count;
    struct obs_candidate rows[OBS_CANDIDATE_MAX];
};
enum obs_compare_status {
    OBS_COMPARE_INSUFFICIENT, OBS_COMPARE_NO_CANDIDATE, OBS_COMPARE_COMPARABLE
};
enum obs_candidate_status { OBS_CAND_UNKNOWN, OBS_CAND_EXCLUDED, OBS_CAND_COMPARABLE };
enum obs_compare_reason {
    OBS_CMP_CONTEXT=1u<<0, OBS_CMP_COVERAGE=1u<<1,
    OBS_CMP_INVENTORY_AGE=1u<<2, OBS_CMP_IDENTITY=1u<<3,
    OBS_CMP_FREQUENCY=1u<<4, OBS_CMP_SCOPE=1u<<5,
    OBS_CMP_CAPABILITY=1u<<6, OBS_CMP_CAPACITY=1u<<7,
    OBS_CMP_BUSY=1u<<8, OBS_CMP_DOMAIN=1u<<9,
    OBS_CMP_REFERENCE_RF=1u<<10, OBS_CMP_TARGET_RF=1u<<11,
    OBS_CMP_WINDOW=1u<<12, OBS_CMP_HISTORY_FULL=1u<<13
};
struct obs_candidate_result {
    struct obs_ap ap;
    enum obs_candidate_status status;
    uint32_t reasons;
    int32_t reference_median_x4, target_median_x4, delta_x4;
    unsigned int rf_count;
    struct obs_history_summary reference, target;
};
struct obs_comparison {
    enum obs_compare_status status;
    uint32_t reasons;
    unsigned int count, comparable_count, excluded_count, unknown_count;
    uint64_t validity_ms; /* Earliest change of any time-dependent input. */
    uint64_t best_id; /* Only when entire inventory resolved; not action. */
    int32_t best_delta_x4;
    struct obs_candidate_result rows[OBS_CANDIDATE_MAX];
};
/* Const history: read at same generation/now; no caller-generated summaries.
 * Only Beacon-to-Beacon for same receiver/client/association; domain attests
 * comparability of whole windows, including cross-band if explicitly known.
 * Input rows are one settled inventory generation; capacity must be bound
 * to its AP, scope, generation and observed no later than inventory capture.
 * Current/candidate context may not contradict any known history stream.
 * Current is the reference AP; inventory contains distinct alternatives only. */
struct obs_comparison obs_compare_candidates(const struct obs_history *history,
    const struct obs_inventory *inventory);
#endif
