/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_OBSERVER_NORMALIZE_H
#define USTEER_OBSERVER_NORMALIZE_H
#include <stdbool.h>
#include <stdint.h>

/* 030.1a: offline-only value contract. Not a daemon adapter or wire ABI. */
enum obs_source { OBS_SOURCE_UNKNOWN, OBS_UPLINK_EVENT, OBS_UPLINK_AVG,
                  OBS_DOWNLINK_BEACON, OBS_DOWNLINK_LINK };
enum obs_age { OBS_AGE_UNKNOWN, OBS_AGE_FRESH, OBS_AGE_STALE, OBS_AGE_INVALID };
enum obs_reason {
    OBS_MISSING = 1u << 0, OBS_CONTEXT = 1u << 1,
    OBS_FREQUENCY = 1u << 2, OBS_SOURCE = 1u << 3,
    OBS_COLLECTION = 1u << 4, OBS_RF_UNKNOWN = 1u << 5,
    OBS_RF_INVALID = 1u << 6, OBS_RF_STALE = 1u << 7,
    OBS_SIGNAL = 1u << 8, OBS_RCPI_CENSORED = 1u << 9,
    OBS_RSNI_LIMITED = 1u << 10, OBS_REPORT_LIMITED = 1u << 11,
    OBS_REPEAT = 1u << 12
};
struct obs_ap {
    uint64_t id, generation;
    uint32_t frequency_mhz;
};
struct obs_context {
    uint64_t session, client, lifecycle, epoch;
    struct obs_ap receiver, target;
    bool settled, associated, local_scope;
};
struct obs_input {
    struct obs_context observed, current;
    enum obs_source source;
    uint64_t now_ms, collected_ms, collection_ttl_ms;
    /* Only explicit synthetic replay identity is supported at this gate.
     * The r24 adapter must not set replay_verified from real receipt/poll IDs. */
    uint64_t rf_ms, rf_ttl_ms, rf_id;
    bool present, collection_time_present, signal_present;
    bool replay_verified, rf_time_present, possible_repeat;
    int32_t uplink_dbm;
    uint16_t rcpi, rsni;
    bool rcpi_present, rsni_present;
    uint32_t report_quality_flags;
    bool compatible_report;
};
struct obs_normalized {
    uint32_t reasons, report_quality_flags;
    enum obs_age collection_age, rf_age;
    enum obs_source source;
    /* signal_known: raw numeric value available, not proof of validity.
     * descriptive: coherent fresh collection, RF age may be unknown.
     * independent_rf: synthetic identity eligible for temporal deduplication;
     * normalization alone never proves uniqueness across observations. */
    bool signal_known, descriptive, independent_rf;
    int32_t signal_dbm_x2;
    uint16_t rcpi, rsni;
    bool rcpi_present, rsni_present;
    uint64_t collection_age_ms, rf_age_ms, rf_id;
};
/* Shared primary-channel domain, not an inference from a center channel. */
bool obs_frequency_supported(uint32_t frequency_mhz);
/* No allocation, external state or callbacks; never grants action eligibility. */
struct obs_normalized obs_normalize(const struct obs_input *in);
#endif
