/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_OBSERVER_DECISION_H
#define USTEER_OBSERVER_DECISION_H
#include "candidates.h"

#define OBS_ENTER_X4 32
#define OBS_EXIT_X4 20
#define OBS_RANGE_X2 12
#define OBS_DWELL_MS UINT64_C(4000)
#define OBS_PAIR_GAP_MS UINT64_C(5000)
#define OBS_PAIR_MIN 3u
#define OBS_DECISION_STATE_BUDGET (32u * 1024u)
enum obs_decision_status {
    OBS_DEC_INSUFFICIENT, OBS_DEC_NO_CANDIDATE, OBS_DEC_STAY,
    OBS_DEC_OBSERVE, OBS_DEC_WOULD_CONSIDER
};
enum obs_decision_reason {
    OBS_DEC_R_DISABLED, OBS_DEC_R_CONTEXT, OBS_DEC_R_CLOCK,
    OBS_DEC_R_COMPARISON, OBS_DEC_R_NO_CANDIDATE, OBS_DEC_R_MARGIN,
    OBS_DEC_R_TEMPORAL, OBS_DEC_R_VARIABILITY, OBS_DEC_R_DWELL,
    OBS_DEC_R_REPEATED, OBS_DEC_R_UNPAIRED, OBS_DEC_R_DISCONTINUITY,
    OBS_DEC_R_SUSTAINED
};
/* One caller-owned zero-initialized state per association. No global daemon
 * state. The caller must never allocate more than OBS_HISTORY_SLOTS states.
 * Disabled clears progress; context/clock watermark retained.
 * A generation change resets; clock regression requires new session and
 * strictly newer generation. Domain/scope changes within a generation block.
 */
struct obs_decision_state {
    struct obs_context context;
    struct obs_ap candidate;
    uint64_t generation, scope_id, domain, last_now;
    uint64_t ref_id, target_id, ref_total, target_total;
    uint64_t ref_first, target_first, ref_last, target_last;
    unsigned int pairs;
    bool bound, blocked, clock_blocked, qualified;
};
struct obs_decision {
    enum obs_decision_status status;
    enum obs_decision_reason reason;
    uint32_t comparison_reasons;
    uint64_t candidate_id, sustained_ms;
    int32_t delta_x4;
    unsigned int pairs;
};
/* Only hypothetical state. Never invoke the legacy policy or action layer. */
struct obs_decision obs_decide(struct obs_decision_state *state,
    const struct obs_history *history, const struct obs_inventory *inventory,
    bool enabled);

/* A deliberately narrow pure reference for frozen policy.c's
 * better_signal_strength subrule only. Not legacy candidate eligibility or
 * an action prediction. Thresholds are already resolved by the fixture;
 * no legacy signal projection from Observer evidence. */
enum obs_legacy_signal {
    OBS_LEGACY_NOT_EVALUATED, OBS_LEGACY_NO_PREFERENCE,
    OBS_LEGACY_SIGNAL, OBS_LEGACY_SIGNAL_AND_BAND
};
struct obs_legacy_signal_input {
    bool signals_known, thresholds_known;
    uint32_t current_freq, target_freq, diff_threshold;
    int32_t current_dbm, target_dbm, current_band_min_dbm, target_band_min_dbm;
};
enum obs_legacy_signal obs_legacy_signal_compare(const struct obs_legacy_signal_input *in);
#endif
