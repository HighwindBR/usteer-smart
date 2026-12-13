/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_OBSERVER_REQUEST_H
#define USTEER_OBSERVER_REQUEST_H
#include "lifetime.h"
#define OBS_REQ_TTL_MS UINT64_C(5000)
#define OBS_REQ_BUDGET (12u * 1024u)

/* Internal capture provenance, never an RF observation. One bounded slot per
 * AP request. All input bindings originate at actual legacy boundaries.
 * A successful take consumes the slot; no publication or Registry here. */
struct obs_req_binding {
    uint64_t session, ap, context, config, gap;
    uint32_t peer;
    uint16_t seq;
};
struct obs_req_stage {
    struct obs_req_binding binding;
    uint64_t ticket, issued_ms, captured_ms, revision;
    uint64_t ids[OBS_LIFE_ENTRY_MAX];
    unsigned int count;
    bool seen, staged, bad;
};
struct obs_req_pool {
    struct obs_req_stage slots[OBS_LIFE_AP_MAX];
    uint64_t serial, last_ms;
    bool blocked;
};
bool obs_req_open(struct obs_req_pool *p, struct obs_req_binding b, uint64_t now);
uint64_t obs_req_data(struct obs_req_pool *p, struct obs_req_binding b, uint64_t now);
bool obs_req_stage_rows(struct obs_req_pool *p, struct obs_req_binding b,
    uint64_t ticket, uint64_t revision, const uint64_t *ids, unsigned int count);
bool obs_req_take(struct obs_req_pool *p, struct obs_req_binding b,
    uint64_t now, uint64_t revision, bool success, struct obs_req_stage *out);
bool obs_req_cancel(struct obs_req_pool *p, uint64_t ap);
void obs_req_clear(struct obs_req_pool *p);
/* Terminal session teardown: clear slots and permanently reject new writes. */
void obs_req_stop(struct obs_req_pool *p);
#endif
