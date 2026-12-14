/* SPDX-License-Identifier: GPL-2.0-only */
#include "runtime_owner.h"
#include <string.h>
typedef char runtime_owner_budget[sizeof(struct obs_runtime_owner)<=128u*1024u?1:-1];

/* Destructive, sticky terminal state. Never rebind this process instance.
 * No timestamp is fabricated to allow a successful coordinator operation. */
static void terminal(struct obs_runtime_owner *o)
{
    memset(&o->coordinator,0,sizeof(o->coordinator));
    o->state.phase=OBS_RUNTIME_TERMINAL;
}
bool obs_runtime_owner_start(struct obs_runtime_owner *o,uint64_t session,uint64_t now)
{
    if(!o || !session || o->state.phase!=OBS_RUNTIME_IDLE || o->state.session)
        return false;
    if(!now || o->coordinator.gate.generation || o->coordinator.core.session) {
        terminal(o);
        return false;
    }
    o->state=(struct obs_runtime_state){.session=session,.serial=1,.last_ms=now,
        .phase=OBS_RUNTIME_WAIT_AUTHORITY};
    return true;
}
bool obs_runtime_owner_boundary(struct obs_runtime_owner *o,uint64_t session,
    enum obs_daemon_boundary_kind kind,uint64_t ap,uint64_t now)
{
    if(!o || session!=o->state.session) return false;
    if(o->state.phase==OBS_RUNTIME_TERMINAL)
        return kind==OBS_DAEMON_BOUNDARY_TERMINAL && !ap;
    if(o->state.phase==OBS_RUNTIME_IDLE) {
        if(session || kind!=OBS_DAEMON_BOUNDARY_TERMINAL || ap) return false;
        terminal(o); return true;
    }
    if(!session || !now || now<o->state.last_ms || o->state.serial==UINT64_MAX ||
       (kind!=OBS_DAEMON_BOUNDARY_PENDING && kind!=OBS_DAEMON_BOUNDARY_REVOKE &&
        kind!=OBS_DAEMON_BOUNDARY_TERMINAL) ||
       ((kind==OBS_DAEMON_BOUNDARY_PENDING)!=!!ap)) {
        terminal(o); return false;
    }
    ++o->state.serial;
    o->state.last_ms=now;
    /* No live authority path. If a separately seeded laboratory fixture
     * exercises this slot, use the exact current writer, no sources at
     * PENDING, and the existing destructive coordinator contract.
     * In normal daemon execution the slot is always uninitialized. */
    struct obs_lease_coordinator *c=&o->coordinator;
    if(c->gate.generation || c->core.session) {
        if(c->gate.authority.session!=session || c->core.session!=session ||
           !c->gate.generation || !c->gate.evaluation_generation) {
            terminal(o); return false;
        }
        struct obs_lease_writer w={session,c->gate.generation,c->gate.evaluation_generation};
        enum obs_reg_status rc;
        if(kind==OBS_DAEMON_BOUNDARY_PENDING)
            rc=obs_lease_coord_tick(c,w,now,NULL);
        else if(kind==OBS_DAEMON_BOUNDARY_REVOKE)
            rc=obs_lease_coord_invalidate(c,w,now);
        else
            rc=obs_lease_coord_stop(c,w,now);
        if(kind!=OBS_DAEMON_BOUNDARY_TERMINAL &&
           (c->gate.stopped || c->core.stopped ||
            (rc!=OBS_REG_CHANGED && rc!=OBS_REG_UNAVAILABLE))) {
            terminal(o); return false;
        }
        if(c->gate.ready || c->core.snapshot.snapshot.ready || c->core.history.used) {
            terminal(o); return false;
        }
    }
    if(kind==OBS_DAEMON_BOUNDARY_TERMINAL) terminal(o);
    return true;
}
bool obs_runtime_owner_state(const struct obs_runtime_owner *o,uint64_t session,
    struct obs_runtime_state *out)
{
    if(!out) return false;
    memset(out,0,sizeof(*out));
    if(!o || !session || session!=o->state.session) return false;
    *out=o->state; return true;
}
