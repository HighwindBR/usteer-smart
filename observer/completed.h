/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_OBSERVER_COMPLETED_H
#define USTEER_OBSERVER_COMPLETED_H
#include "request.h"
#define OBS_COMPLETED_ROWS 32u
#define OBS_COMPLETED_BUDGET (16u * 1024u)

/* One completed per-AP collection, NOT global census, RF identity or
 * evidence of configured scope. Original DATA time, separate capture token
 * minted only at successful terminal completion. No legacy pointers.
 * Caller supplies actual consumed request and post-settlement identities.
 * Global revision fence is deliberately conservative until finer-grained
 * invalidation is proven. No fresh IDs/times on read. */
struct obs_completed_fence {
    uint64_t session, ap, context, config, gap, revision;
    uint32_t peer;
    int frequency;
};
struct obs_completed_row {
    uint64_t client, entry, epoch;
};
struct obs_completed_ap {
    struct obs_completed_fence fence;
    uint64_t request_ticket, capture_id, captured_ms, completed_ms;
    unsigned int count;
    bool valid;
    struct obs_completed_row rows[OBS_COMPLETED_ROWS];
};
struct obs_completed_pool {
    struct obs_completed_ap slots[OBS_LIFE_AP_MAX];
    uint64_t session, serial, last_ms;
    bool blocked;
};
/* Drop on a new request; preserve prior ticket watermark. Forget on actual
 * destruction only (AP identity never reissued). Clear on terminal stop. */
void obs_completed_drop(struct obs_completed_pool *p, uint64_t ap);
void obs_completed_forget(struct obs_completed_pool *p, uint64_t ap);
void obs_completed_clear(struct obs_completed_pool *p);
bool obs_completed_record(struct obs_completed_pool *p, const struct obs_req_stage *s,
    struct obs_completed_fence f, uint64_t now, const struct obs_life_entry *rows);
bool obs_completed_read(const struct obs_completed_pool *p,
    struct obs_completed_fence f, uint64_t now, struct obs_completed_ap *out);
#endif
