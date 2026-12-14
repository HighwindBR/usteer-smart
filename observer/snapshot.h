/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_OBSERVER_SNAPSHOT_H
#define USTEER_OBSERVER_SNAPSHOT_H
#include "decision.h"

#define OBS_SCHEMA_VERSION 1u
#define OBS_ALGORITHM_VERSION 1u
#define OBS_SNAPSHOT_ROWS 32u
#define OBS_PAGE_DEFAULT 16u
#define OBS_SNAPSHOT_TTL_MS UINT64_C(5000)
#define OBS_SNAPSHOT_BUDGET (16u*1024u)
#define OBS_RESPONSE_BUDGET (32u*1024u)

/* Trusted writer only. No raw station/AP IDs in public projection.
 * association_key is process-local internal identity used only to reject
 * duplicates, not public ordering. No address, name, pointer, or free text accepted.
 * evaluation_ms and validity_ms describe the evaluated result, not reads.
 * Each row must carry its original context generation. A producer must
 * invalidate on lifecycle/config/enable changes; publication after explicit
 * invalidation requires a strictly newer context generation. */
struct obs_publish_row {
    uint64_t association_key, context_generation, evaluation_ms, validity_ms;
    struct obs_decision decision;
    uint32_t current_frequency, candidate_frequency;
};
struct obs_public_row {
    uint64_t evaluation_ms, validity_ms, sustained_ms;
    uint32_t row_id, current_frequency, candidate_frequency, comparison_reasons;
    enum obs_decision_status status;
    enum obs_decision_reason reason;
    int32_t delta_x4;
    unsigned int pairs;
    bool comparison_known;
};
struct obs_snapshot {
    uint64_t instance, generation, context_generation, published_ms, validity_ms;
    unsigned int count;
    bool ready;
    struct obs_public_row rows[OBS_SNAPSHOT_ROWS];
};
/* Serialized single-writer/event-loop contract; no concurrent calls.
 * instance is a unique opaque nonzero process-incarnation token supplied
 * by trusted runtime; never a MAC, PID, wall clock or persistent identity.
 * Keep watermarks across invalidation. Zero initialize once per instance. */
struct obs_snapshot_store {
    struct obs_snapshot snapshot;
    uint64_t last_now, generation, context_generation, instance, evaluation_floor_ms;
    bool clock_blocked, fenced;
};
enum obs_snapshot_status {
    OBS_SNAP_OK, OBS_SNAP_INVALID, OBS_SNAP_RETRY, OBS_SNAP_UNAVAILABLE,
    OBS_SNAP_EXPIRED, OBS_SNAP_OVERFLOW, OBS_SNAP_CLOCK, OBS_SNAP_DENIED
};
struct obs_publish {
    uint64_t context_generation, now_ms;
    unsigned int count;
    bool complete;
    struct obs_publish_row rows[OBS_SNAPSHOT_ROWS];
};
/* New publication or invalidation destroys previous readable generation.
 * Failed current publication revokes old results; no partial publication.
 * Older writer generations must not revoke newer results. */
enum obs_snapshot_status obs_snapshot_init(struct obs_snapshot_store *s,uint64_t instance);
enum obs_snapshot_status obs_snapshot_invalidate(struct obs_snapshot_store *s,
    uint64_t context_generation,uint64_t now_ms);
/* Same-generation evidence change: revoke page/cursor without fencing
 * a newly evaluated result in that generation. Single writer only. */
enum obs_snapshot_status obs_snapshot_discard(struct obs_snapshot_store *s,
    uint64_t context_generation,uint64_t now_ms);
enum obs_snapshot_status obs_snapshot_publish(struct obs_snapshot_store *s,
    const struct obs_publish *p);

/* Typed internal request, not a network parser or authentication mechanism.
 * authorized is passed by trusted caller ONLY after external ACL checks.
 * First page: no cursor, offset=0, instance=generation=0.
 * Continuation: both token fields and positive offset, same instance/gen.
 * limit_present distinguishes omitted default from invalid explicit zero. */
struct obs_page_request {
    uint64_t instance,generation;
    unsigned int offset,limit;
    bool cursor_present,limit_present;
};
struct obs_page {
    unsigned int schema_version,algorithm_version,total,count,next_offset;
    uint64_t instance,generation,published_ms,validity_ms;
    bool more,observation_only;
    struct obs_public_row rows[OBS_SNAPSHOT_ROWS];
};
/* On any error, output contains no rows or metadata. Reads never update
 * store, refresh expiry, evaluate decisions or schedule work. now is an
 * authoritative monotonic clock supplied by runtime, not the client. */
enum obs_snapshot_status obs_snapshot_read(const struct obs_snapshot_store *s,
    const struct obs_page_request *q,uint64_t now,bool authorized,struct obs_page *out);
#endif
