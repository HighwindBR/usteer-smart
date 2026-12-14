/* SPDX-License-Identifier: GPL-2.0-only */
#include "lease_coordinator.h"
#include "coordinator_internal.h"
#include <string.h>
typedef char lease_coord_budget[sizeof(struct obs_lease_coordinator)<=128u*1024u?1:-1];
static enum obs_reg_status identity(const struct obs_lease_coordinator *c,struct obs_lease_writer w)
{
    if(!c || !c->gate.generation || !w.session || !w.proof || !w.evaluation)
        return OBS_REG_INVALID;
    if(w.session!=c->gate.authority.session || w.proof!=c->gate.generation ||
       w.evaluation!=c->gate.evaluation_generation) return OBS_REG_RETRY;
    if(c->core.stopped) return c->core.terminal;
    return OBS_REG_OK;
}
static enum obs_reg_status sync(struct obs_lease_coordinator *c,enum obs_reg_status rc)
{
    if(c->gate.stopped) return obs_core_stop(&c->core,c->gate.terminal);
    rc=obs_core_sync(&c->core,c->gate.generation,c->gate.evaluation_generation,c->gate.last_now,rc);
    if(c->core.stopped)
        (void)obs_lease_gate_stop(&c->gate,c->gate.authority.session,c->gate.generation,c->gate.last_now);
    return rc;
}
static void finish(struct obs_lease_coordinator *c,struct obs_lease_writer w,uint64_t now,bool revoke)
{
    if(c->core.stopped)
        (void)obs_lease_gate_stop(&c->gate,w.session,w.proof,now);
    else if(revoke) (void)obs_lease_coord_invalidate(c,w,now);
}
enum obs_reg_status obs_lease_coord_init(struct obs_lease_coordinator *c,
    const struct obs_continuity *state,const struct obs_discovery *d,uint64_t now)
{
    if(!c || c->gate.generation || c->core.session) return OBS_REG_INVALID;
    enum obs_reg_status rc=obs_lease_gate_init(&c->gate,state,d,now);
    if(rc!=OBS_REG_OK) return rc;
    rc=obs_core_init(&c->core,c->gate.authority.session,now);
    if(rc!=OBS_REG_OK)
        (void)obs_lease_gate_stop(&c->gate,c->gate.authority.session,c->gate.generation,now);
    return rc;
}
enum obs_reg_status obs_lease_coord_commit(struct obs_lease_coordinator *c,
    struct obs_lease_writer w,uint64_t now,const struct obs_lease_sources *src)
{
    enum obs_reg_status rc=identity(c,w);
    if(rc!=OBS_REG_OK) return rc;
    return sync(c,obs_lease_gate_commit(&c->gate,w.session,w.proof,now,src));
}
#ifndef USTEER_OBSERVER_RUNTIME_ONLY
enum obs_reg_status obs_lease_coord_commit_synthetic_uninterrupted(struct obs_lease_coordinator *c,
    struct obs_lease_writer w,uint64_t now,const struct obs_lease_sources *src)
{
    enum obs_reg_status rc=identity(c,w);
    if(rc!=OBS_REG_OK) return rc;
    return sync(c,obs_lease_gate_commit_synthetic_uninterrupted(&c->gate,w.session,w.proof,now,src));
}
#endif
enum obs_reg_status obs_lease_coord_tick(struct obs_lease_coordinator *c,
    struct obs_lease_writer w,uint64_t now,const struct obs_lease_sources *src)
{
    enum obs_reg_status rc=identity(c,w);
    if(rc!=OBS_REG_OK) return rc;
    return sync(c,obs_lease_gate_tick(&c->gate,w.session,w.proof,now,src));
}
enum obs_reg_status obs_lease_coord_invalidate(struct obs_lease_coordinator *c,
    struct obs_lease_writer w,uint64_t now)
{
    enum obs_reg_status rc=identity(c,w);
    if(rc!=OBS_REG_OK) return rc;
    return sync(c,obs_lease_gate_invalidate(&c->gate,w.session,w.proof,now));
}
enum obs_reg_status obs_lease_coord_stop(struct obs_lease_coordinator *c,
    struct obs_lease_writer w,uint64_t now)
{
    enum obs_reg_status rc=identity(c,w);
    if(rc!=OBS_REG_OK) return rc;
    return sync(c,obs_lease_gate_stop(&c->gate,w.session,w.proof,now));
}
enum obs_history_status obs_lease_coord_ingest(struct obs_lease_coordinator *c,
    struct obs_lease_writer w,uint64_t capture_id,const struct obs_input *in,const struct obs_lease_sources *src)
{
    if(!in || in->current.session!=w.session) return OBS_H_INVALID;
    enum obs_reg_status rc=obs_lease_coord_tick(c,w,in->now_ms,src);
    if(rc!=OBS_REG_OK) return rc==OBS_REG_CLOCK?OBS_H_CLOCK:OBS_H_GENERATION;
    struct obs_registered_context ctx;
    rc=obs_lease_gate_evaluation_lookup(&c->gate,w.session,w.proof,w.evaluation,
        in->current.client,in->now_ms,src,&ctx);
    bool revoke;
    enum obs_history_status hr=obs_core_ingest(&c->core,&c->gate.active.census,
        rc==OBS_REG_OK?&ctx:NULL,capture_id,in,&revoke);
    finish(c,w,in->now_ms,revoke);
    return hr;
}
enum obs_reg_status obs_lease_coord_evaluate(struct obs_lease_coordinator *c,
    struct obs_lease_writer w,const struct obs_inventory *v,const struct obs_lease_sources *src,struct obs_decision *out)
{
    if(!out) return OBS_REG_INVALID;
    *out=(struct obs_decision){.status=OBS_DEC_INSUFFICIENT,.reason=OBS_DEC_R_CONTEXT};
    if(!v) return OBS_REG_INVALID;
    if(v->current.session!=w.session || v->generation!=w.evaluation) return OBS_REG_RETRY;
    enum obs_reg_status rc=obs_lease_coord_tick(c,w,v->now_ms,src);
    if(rc!=OBS_REG_OK) return rc;
    struct obs_registered_context ctx;
    rc=obs_lease_gate_evaluation_lookup(&c->gate,w.session,w.proof,w.evaluation,
        v->current.client,v->now_ms,src,&ctx);
    bool revoke;
    rc=obs_core_evaluate(&c->core,&c->gate.active.census,rc==OBS_REG_OK?&ctx:NULL,v,out,&revoke);
    finish(c,w,v->now_ms,revoke);
    return rc;
}
enum obs_snapshot_status obs_lease_coord_publish(struct obs_lease_coordinator *c,
    struct obs_lease_writer w,uint64_t now,const struct obs_lease_sources *src)
{
    enum obs_reg_status rc=obs_lease_coord_tick(c,w,now,src);
    if(rc!=OBS_REG_OK) return obs_core_snap_status(rc);
    uint64_t ttl=OBS_REG_TTL_MS-(now-c->gate.active.proof.validated_ms);
    bool revoke;
    enum obs_snapshot_status sr=obs_core_publish(&c->core,&c->gate.active.census,now,ttl,&revoke);
    finish(c,w,now,revoke);
    return sr;
}
enum obs_snapshot_status obs_lease_coord_read(const struct obs_lease_coordinator *c,
    struct obs_lease_writer w,const struct obs_page_request *q,uint64_t now,
    const struct obs_lease_sources *src,bool authorized,struct obs_page *out)
{
    if(!out) return OBS_SNAP_INVALID;
    memset(out,0,sizeof(*out));
    if(!authorized) return OBS_SNAP_DENIED;
    if(!q) return OBS_SNAP_INVALID;
    enum obs_reg_status rc=identity(c,w);
    if(rc!=OBS_REG_OK) return obs_core_snap_status(rc);
    struct obs_leased_census verified;
    uint64_t ttl;
    rc=obs_lease_gate_read(&c->gate,w.session,w.proof,now,src,&verified,&ttl);
    if(rc!=OBS_REG_OK) return obs_core_snap_status(rc);
    return obs_core_read(&c->core,q,now,out);
}
