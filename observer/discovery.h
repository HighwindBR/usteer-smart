/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_OBSERVER_DISCOVERY_H
#define USTEER_OBSERVER_DISCOVERY_H
#include "lifetime.h"
#define OBS_DISCOVERY_TTL_MS UINT64_C(5000)

/* Evidence of ONE existing broker-visible hostapd.* enumeration.
 * Not configured scope, live topology, atomic snapshot or RF evidence.
 * No names, pointers or heap. No refresh on read or individual AP update.
 * Only actual lookup callbacks and successful terminal return may seal it.
 * Use the original lookup start as conservative lower bound on capture age. */
struct obs_discovery_member {
    uint64_t ap;
    uint32_t peer;
};
struct obs_discovery {
    struct obs_discovery_member members[OBS_LIFE_AP_MAX];
    uint64_t session, config, captured_ms, completed_ms, serial;
    unsigned int count;
    bool active, valid, bad, blocked;
};
bool obs_discovery_begin(struct obs_discovery *d, uint64_t session,
    uint64_t config, uint64_t now, bool subscribed);
bool obs_discovery_note(struct obs_discovery *d, uint32_t peer);
bool obs_discovery_bind(struct obs_discovery *d, uint32_t peer, uint64_t ap);
void obs_discovery_invalidate(struct obs_discovery *d);
bool obs_discovery_finish(struct obs_discovery *d, uint64_t session,
    uint64_t config, uint64_t now, bool success, unsigned int matched);
bool obs_discovery_read(const struct obs_discovery *d, uint64_t session,
    uint64_t config, uint64_t now, struct obs_discovery *out);
#endif
