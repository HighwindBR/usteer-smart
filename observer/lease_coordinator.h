/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_OBSERVER_LEASE_COORDINATOR_H
#define USTEER_OBSERVER_LEASE_COORDINATOR_H
#include "coordinator.h"
#include "lease_gate.h"
/* Offline synthetic authority only. Single writer; source pointers are
 * immutable during each call. Every observed loss MUST tick. No real
 * daemon authority or permission to use direct renewal in daemon. */
struct obs_lease_coordinator {
    struct obs_lease_gate gate;
    struct obs_coord_core core;
};
struct obs_lease_writer { uint64_t session,proof,evaluation; };
enum obs_reg_status obs_lease_coord_init(struct obs_lease_coordinator *c,
    const struct obs_continuity *state,const struct obs_discovery *d,uint64_t now);
enum obs_reg_status obs_lease_coord_commit(struct obs_lease_coordinator *c,
    struct obs_lease_writer w,uint64_t now,const struct obs_lease_sources *src);
#ifndef USTEER_OBSERVER_RUNTIME_ONLY
enum obs_reg_status obs_lease_coord_commit_synthetic_uninterrupted(struct obs_lease_coordinator *c,
    struct obs_lease_writer w,uint64_t now,const struct obs_lease_sources *src);
#endif
enum obs_reg_status obs_lease_coord_tick(struct obs_lease_coordinator *c,
    struct obs_lease_writer w,uint64_t now,const struct obs_lease_sources *src);
enum obs_reg_status obs_lease_coord_invalidate(struct obs_lease_coordinator *c,
    struct obs_lease_writer w,uint64_t now);
enum obs_reg_status obs_lease_coord_stop(struct obs_lease_coordinator *c,
    struct obs_lease_writer w,uint64_t now);
enum obs_history_status obs_lease_coord_ingest(struct obs_lease_coordinator *c,
    struct obs_lease_writer w,uint64_t capture_id,const struct obs_input *in,const struct obs_lease_sources *src);
enum obs_reg_status obs_lease_coord_evaluate(struct obs_lease_coordinator *c,
    struct obs_lease_writer w,const struct obs_inventory *v,const struct obs_lease_sources *src,struct obs_decision *out);
enum obs_snapshot_status obs_lease_coord_publish(struct obs_lease_coordinator *c,
    struct obs_lease_writer w,uint64_t now,const struct obs_lease_sources *src);
enum obs_snapshot_status obs_lease_coord_read(const struct obs_lease_coordinator *c,
    struct obs_lease_writer w,const struct obs_page_request *q,uint64_t now,
    const struct obs_lease_sources *src,bool authorized,struct obs_page *out);
#endif
