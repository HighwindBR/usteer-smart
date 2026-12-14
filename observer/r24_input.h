/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_OBSERVER_R24_INPUT_H
#define USTEER_OBSERVER_R24_INPUT_H
#include "normalize.h"
#include "../telemetry.h"

/* Offline adapter contract. A future daemon hook must capture this binding
 * at collection/reception, reconcile the association, and invalidate on
 * deletion/context change. Never reconstruct captured from current at read.
 * capture_id is a nonzero producer-assigned monotonic token per stream;
 * it must persist across reads of the same collection, not come from a poll.
 * BSSIDs are internal identity checks, never emitted by the Observer API. */
struct obs_r24_binding {
    struct obs_context captured, current;
    uint64_t captured_ms, capture_id;
    bool capture_bound;
    /* The legacy epoch may legitimately be zero and is NOT the opaque
     * Observer epoch. Both must be independently bound at the appropriate
     * boundaries; matching numeric values is not a translation. */
    uint64_t captured_legacy_epoch, current_legacy_epoch;
    bool legacy_epochs_bound;
    uint8_t receiver_bssid[6], target_bssid[6];
};
/* Internal value-only bridge; r24 never supplies verified RF identity. */
struct obs_r24_observation {
    struct obs_input input;
    uint64_t capture_id;
};
struct obs_r24_observation obs_r24_uplink_observation(
    const struct usteer_uplink_sample *sample, const struct obs_r24_binding *binding,
    uint64_t now, uint64_t ttl);
struct obs_r24_observation obs_r24_downlink_observation(
    const struct usteer_telemetry_sample *sample, enum usteer_measurement_source source,
    const struct obs_r24_binding *binding, uint64_t now, uint32_t ttl,
    bool quality_available, uint32_t quality_flags);
struct obs_normalized obs_r24_uplink(const struct usteer_uplink_sample *sample,
    const struct obs_r24_binding *binding, uint64_t now, uint64_t ttl);
struct obs_normalized obs_r24_downlink(const struct usteer_telemetry_sample *sample,
    enum usteer_measurement_source source, const struct obs_r24_binding *binding,
    uint64_t now, uint32_t ttl, bool quality_available, uint32_t quality_flags);
#endif
