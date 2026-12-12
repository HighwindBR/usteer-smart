/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_OBSERVER_R24_INPUT_H
#define USTEER_OBSERVER_R24_INPUT_H
#include "normalize.h"
#include "../telemetry.h"

/* Offline adapter contract. A future daemon hook must capture this binding
 * at collection/reception, reconcile the association, and invalidate on
 * deletion/context change. Never reconstruct captured from current at read.
 * BSSIDs are internal identity checks, never emitted by the Observer API. */
struct obs_r24_binding {
    struct obs_context captured, current;
    uint64_t captured_ms;
    bool capture_bound;
    uint8_t receiver_bssid[6], target_bssid[6];
};
struct obs_normalized obs_r24_uplink(const struct usteer_uplink_sample *sample,
    const struct obs_r24_binding *binding, uint64_t now, uint64_t ttl);
struct obs_normalized obs_r24_downlink(const struct usteer_telemetry_sample *sample,
    enum usteer_measurement_source source, const struct obs_r24_binding *binding,
    uint64_t now, uint32_t ttl, bool quality_available, uint32_t quality_flags);
#endif
