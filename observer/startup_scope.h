/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_OBSERVER_STARTUP_SCOPE_H
#define USTEER_OBSERVER_STARTUP_SCOPE_H
#include "scope.h"
#include "completed.h"

/* Offline-only provisional startup diagnostic. Never produces a mapping,
 * closed scope, census, continuity authority, proof or evaluation token.
 * The original mapping can be revoked independently and never rebound.
 * The caller must supply exact current membership in configured order,
 * from actual live sources, not from the original discovery cache.
 * Single serialized writer; immutable nonoverlapping inputs during calls.
 * Every unknown loss must revoke; no inferred or coalesced transitions. */
struct obs_startup_member {
    uint64_t ap, context;
    uint32_t peer;
    int frequency; /* zero = not yet learned */
    bool enabled, subscribed;
};
struct obs_startup_view {
    uint64_t session, config, gap, revision;
    unsigned int count;
    struct obs_startup_member members[OBS_LIFE_AP_MAX];
};
struct obs_startup_scope {
    struct obs_startup_view view;
    uint64_t original_gap, discovery_id, discovery_ms, discovery_completed_ms;
    uint64_t floor_ms, request_floor, capture_floor;
    bool started, blocked;
};
enum obs_startup_boundary {
    OBS_STARTUP_CONTEXT, /* exactly one explicitly observed AP context change */
    OBS_STARTUP_REVISION /* exactly one observed non-context lifetime revision */
};
enum obs_startup_status {
    OBS_STARTUP_INVALID, OBS_STARTUP_BLOCKED, OBS_STARTUP_EXPIRED,
    OBS_STARTUP_WAIT_CONTEXT, OBS_STARTUP_WAIT_CAPTURE,
    OBS_STARTUP_CANDIDATE /* diagnostic ONLY; independent authority still absent */
};
bool obs_startup_begin(struct obs_startup_scope *s,const struct obs_scope_mapping *m,
    const struct obs_discovery *d,const struct obs_startup_view *v,
    const struct obs_req_pool *r,const struct obs_completed_pool *p,uint64_t now);
/* Known boundary after its mutation, with one exact transition. It raises
 * both watermarks, including requests already issued but not yet captured.
 * Wrong session is nonmutating. Any ambiguous current transition blocks. */
bool obs_startup_transition(struct obs_startup_scope *s,enum obs_startup_boundary kind,
    uint64_t ap,const struct obs_discovery *d,const struct obs_startup_view *v,
    const struct obs_req_pool *r,const struct obs_completed_pool *p,uint64_t now);
bool obs_startup_revoke(struct obs_startup_scope *s,uint64_t session);
/* Const status only. Revalidates original discovery, current view and
 * fresh, post-boundary complete capture set. No new observation or TTL. */
enum obs_startup_status obs_startup_check(const struct obs_startup_scope *s,
    const struct obs_discovery *d,const struct obs_startup_view *v,
    const struct obs_req_pool *r,const struct obs_completed_pool *p,uint64_t now);
#endif
