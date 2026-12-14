/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_OBSERVER_COORDINATOR_INTERNAL_H
#define USTEER_OBSERVER_COORDINATOR_INTERNAL_H
#include "coordinator.h"
/* Private owner helpers. All census/context inputs must have been checked
 * at the exact current writer boundary. They grant no authority. */
enum obs_reg_status obs_core_init(struct obs_coord_core *c,uint64_t session,uint64_t now);
enum obs_reg_status obs_core_stop(struct obs_coord_core *c,enum obs_reg_status reason);
enum obs_reg_status obs_core_sync(struct obs_coord_core *c,uint64_t proof,uint64_t evaluation,
    uint64_t now,enum obs_reg_status status);
enum obs_history_status obs_core_ingest(struct obs_coord_core *c,const struct obs_census *census,
    const struct obs_registered_context *ctx,uint64_t capture_id,const struct obs_input *in,bool *revoke);
enum obs_reg_status obs_core_evaluate(struct obs_coord_core *c,const struct obs_census *census,
    const struct obs_registered_context *ctx,const struct obs_inventory *v,struct obs_decision *out,bool *revoke);
enum obs_snapshot_status obs_core_publish(struct obs_coord_core *c,const struct obs_census *census,
    uint64_t now,uint64_t ttl,bool *revoke);
enum obs_snapshot_status obs_core_snap_status(enum obs_reg_status rc);
enum obs_snapshot_status obs_core_read(const struct obs_coord_core *c,
    const struct obs_page_request *q,uint64_t now,struct obs_page *out);
#endif
