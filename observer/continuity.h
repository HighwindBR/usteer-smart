/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_OBSERVER_CONTINUITY_H
#define USTEER_OBSERVER_CONTINUITY_H
#include "assembly.h"

/* Alternative B, offline authority boundary. The expected set MUST be
 * independently configured and authenticated by a trusted lab producer.
 * A broker enumeration alone is not authority. No scope inferred from
 * capture success. Original discovery never acquires a new timestamp.
 * One-shot binding; a gap/expiry/mismatch requires a new session.
 * Empty scope cannot obtain a renewable lease from zero observations. */
struct obs_continuity_member {
    uint64_t ap, scope_id;
    uint32_t peer;
};
struct obs_continuity_authority {
    uint64_t session, config, gap, scope_token;
    unsigned int count;
    bool verified, event_continuity;
    struct obs_continuity_member members[OBS_REG_AP_MAX];
};
struct obs_continuity_record {
    uint64_t session, config, gap, revision, scope_token;
    uint64_t discovery_id, discovery_ms;
    uint64_t lease_id, validated_ms, completed_ms;
    unsigned int count;
    uint64_t capture_ids[OBS_REG_AP_MAX], capture_ms[OBS_REG_AP_MAX];
};
struct obs_continuity {
    struct obs_continuity_authority authority;
    struct obs_continuity_record active;
    uint64_t last_ms, serial;
    bool bound, ready, blocked;
};
enum obs_continuity_status {
    OBS_CONT_OK, OBS_CONT_WAIT, OBS_CONT_REPLAY, OBS_CONT_SCOPE,
    OBS_CONT_EXPIRED, OBS_CONT_CLOCK, OBS_CONT_BLOCKED
};
/* Start at a trusted boundary, while original discovery is fresh.
 * Bind immutable membership; per-AP context can change only if external
 * continuity remains proven, and new current captures are required. */
bool obs_continuity_bind(struct obs_continuity *s,
    const struct obs_continuity_authority *authority,
    const struct obs_discovery *discovery, uint64_t now);
void obs_continuity_revoke(struct obs_continuity *s);
/* Called only at an actual terminal capture event, not at a read, timer,
 * assembly or polling boundary. event_capture must be the newest accepted
 * capture token at that terminal event; every member must advance since
 * the previous lease. Current fences are independent live inputs.
 * WAIT is incomplete; REPLAY never changes the lease. */
enum obs_continuity_status obs_continuity_observe(struct obs_continuity *s,
    const struct obs_discovery *discovery, const struct obs_completed_pool *pool,
    const struct obs_closed_scope *current, uint64_t scope_token,
    uint64_t event_capture, uint64_t now);
/* Const read, never renew. Current membership/fences must still match.
 * This is a separate proof record, NOT obs_census.topology_ms/id. */
bool obs_continuity_read(const struct obs_continuity *s,
    const struct obs_discovery *discovery, const struct obs_completed_pool *pool,
    const struct obs_closed_scope *current, uint64_t scope_token,
    uint64_t now, struct obs_continuity_record *out);
/* Separate envelope. Do NOT feed census alone into legacy Registry to
 * bypass original topology TTL. Future continuity-aware consumer must
 * verify both domains and synchronously invalidate dependent state. */
struct obs_leased_census {
    struct obs_census census;
    struct obs_continuity_record proof;
};
enum obs_assembly_status obs_assemble_leased(const struct obs_continuity *state,
    const struct obs_discovery *discovery,const struct obs_completed_pool *pool,
    const struct obs_closed_scope *scope,uint64_t scope_token,
    uint64_t registry_generation,uint64_t now,struct obs_leased_census *out);
#endif
