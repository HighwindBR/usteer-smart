/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_OBSERVER_ASSEMBLY_H
#define USTEER_OBSERVER_ASSEMBLY_H
#include "discovery.h"
#include "completed.h"
#include "registry.h"

/* Trusted explicit closed-scope input, NOT derived from discovery alone.
 * No daemon producer currently attests this contract. Test-only assembly
 * until configured membership, event/transport continuity and scope source
 * are proven. Each member is enabled, local, and expected; disabled or
 * unobserved members must not be silently removed from the expected set.
 * The attestation binds the original topology token and time; current
 * fences must be sampled by the orchestrator, not reconstructed from cache.
 * No token/time minting or Registry mutation here. */
struct obs_scope_member {
    struct obs_completed_fence fence;
    uint64_t scope_id;
};
struct obs_closed_scope {
    uint64_t session, config, gap, revision, topology_id, topology_ms;
    unsigned int count;
    bool authoritative, continuous;
    struct obs_scope_member members[OBS_REG_AP_MAX];
};
enum obs_assembly_status {
    OBS_ASSEMBLY_OK, OBS_ASSEMBLY_SCOPE, OBS_ASSEMBLY_STALE,
    OBS_ASSEMBLY_CAPTURE, OBS_ASSEMBLY_OVERFLOW, OBS_ASSEMBLY_AMBIGUOUS,
    OBS_ASSEMBLY_SKEW, OBS_ASSEMBLY_INVALID
};
/* All inputs immutable and nonoverlapping with out. On any failure out
 * is zeroed; successful output is only a candidate for the Registry.
 * No implicit generation selection, no freshness update except now_ms. */
enum obs_assembly_status obs_assemble(const struct obs_discovery *discovery,
    const struct obs_completed_pool *pool, const struct obs_closed_scope *scope,
    uint64_t registry_generation, uint64_t now, struct obs_census *out);
#endif
