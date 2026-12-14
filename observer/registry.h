/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_OBSERVER_REGISTRY_H
#define USTEER_OBSERVER_REGISTRY_H
#include "snapshot.h"

#define OBS_REG_AP_MAX 16u
#define OBS_REG_CLIENT_MAX OBS_SNAPSHOT_ROWS
#define OBS_REG_TTL_MS UINT64_C(5000)
#define OBS_REG_SKEW_MS UINT64_C(1000)
#define OBS_REG_BUDGET (16u*1024u)

/* Settled, complete local census assembled by a trusted producer from
 * existing callbacks. This is not a new measurement or a global atomic
 * hostapd snapshot. Identity is opaque, never pointer/MAC/SSID.
 * entry_lifetime must not repeat within a process incarnation.
 * Independent topology and per-AP capture tokens are monotonic within
 * their producer domain, stable on replay. They are NOT RF identities.
 * Never generate tokens or capture times at read/assembly. */
struct obs_census_ap {
    struct obs_ap ap;
    uint64_t scope_id, captured_ms, capture_id;
    unsigned int associated;
    bool settled, complete;
};
struct obs_census_client {
    uint64_t client, entry_lifetime, epoch;
    struct obs_ap receiver;
};
struct obs_census {
    uint64_t session, generation, now_ms, topology_ms, topology_id;
    unsigned int ap_count, client_count;
    bool topology_complete;
    struct obs_census_ap aps[OBS_REG_AP_MAX];
    struct obs_census_client clients[OBS_REG_CLIENT_MAX];
};
struct obs_registry {
    struct obs_census active;
    uint64_t session,generation,last_now,floor_ms;
    bool ready,blocked;
};
enum obs_reg_status {
    OBS_REG_OK, OBS_REG_CHANGED, OBS_REG_INVALID, OBS_REG_RETRY,
    OBS_REG_UNAVAILABLE, OBS_REG_EXPIRED, OBS_REG_OVERFLOW, OBS_REG_CLOCK,
    OBS_REG_NOT_FOUND
};
struct obs_registered_context {
    struct obs_context context;
    uint64_t generation,scope_id,validity_ms;
};
/* Initialize zeroed store once with a nonzero process/session identity.
 * On CHANGED or revocation caller resets dependent history/decisions and
 * snapshot immediately. No RF identity or capture token created here.
 * Caller must bind input at actual capture, not reconstruct from reads. */
enum obs_reg_status obs_registry_init(struct obs_registry *r,uint64_t session,uint64_t now);
enum obs_reg_status obs_registry_invalidate(struct obs_registry *r,
    uint64_t generation,uint64_t now);
enum obs_reg_status obs_registry_commit(struct obs_registry *r,const struct obs_census *c);
/* Read-only freshness, including a complete empty census. */
enum obs_reg_status obs_registry_check(const struct obs_registry *r,uint64_t session,
    uint64_t generation,uint64_t now,uint64_t *validity_ms);
enum obs_reg_status obs_registry_lookup(const struct obs_registry *r,uint64_t session,
    uint64_t generation,uint64_t client,uint64_t now,struct obs_registered_context *out);
#endif
