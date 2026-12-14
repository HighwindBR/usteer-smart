/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_OBSERVER_COORDINATOR_H
#define USTEER_OBSERVER_COORDINATOR_H
#include "registry.h"

/* Shared private evaluation storage, only owners may mutate. */
struct obs_coord_core {
    struct obs_history history;
    struct obs_decision_state decisions[OBS_REG_CLIENT_MAX];
    struct obs_snapshot_store snapshot;
    struct obs_publish_row evaluated[OBS_REG_CLIENT_MAX];
    /* Independent from the pending publication cache: new collections
     * cannot silently extend the last evaluated continuity horizon. */
    struct { uint64_t at_ms,validity_ms; } evaluated_horizon[OBS_REG_CLIENT_MAX];
    uint64_t last_now, evaluation_floor_ms;
    enum obs_reg_status terminal;
    bool stopped;
    uint64_t session, proof_generation, evaluation_generation;
};

/* Offline single-writer owner. Only explicitly trusted synthetic census
 * producers at this gate; NOT connected to daemon or authority grant.
 * All dependent writes must be bracketed by this owner. Do not mutate
 * its component stores directly except in the isolated test fixture.
 * Read paths are const and never renew evidence. */
struct obs_coordinator {
    struct obs_registry registry;
    struct obs_coord_core core;
};
enum obs_reg_status obs_coord_init(struct obs_coordinator *c,uint64_t session,uint64_t now);
enum obs_reg_status obs_coord_commit(struct obs_coordinator *c,const struct obs_census *in);
enum obs_reg_status obs_coord_invalidate(struct obs_coordinator *c,uint64_t session,
    uint64_t generation,uint64_t now);
/* Writer-side check synchronously revokes expired evidence (also empty),
 * or terminally blocks on rollback. Old generation never mutates. */
enum obs_reg_status obs_coord_tick(struct obs_coordinator *c,uint64_t session,
    uint64_t generation,uint64_t now);
/* Trusted replay producer only; never relabels input or grants local_scope. */
enum obs_history_status obs_coord_ingest(struct obs_coordinator *c,
    uint64_t generation,uint64_t capture_id,const struct obs_input *in);
enum obs_reg_status obs_coord_evaluate(struct obs_coordinator *c,
    const struct obs_inventory *v,struct obs_decision *out);
/* Publish only actual evaluations from this exact batch time; no caller
 * supplied decision, timestamp or row. Offline-only. */
enum obs_snapshot_status obs_coord_publish(struct obs_coordinator *c,
    uint64_t session,uint64_t generation,uint64_t now);
enum obs_snapshot_status obs_coord_read(const struct obs_coordinator *c,
    const struct obs_page_request *q,uint64_t now,bool authorized,struct obs_page *out);
#endif
