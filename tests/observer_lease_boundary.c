/* SPDX-License-Identifier: GPL-2.0-only */
#include "observer_lease_boundary_fixture.h"
#define OBS_TEST_LEASE_SESSION UINT64_C(9001)
#include "observer_lease_replay_fixture.h"

static bool armed;
/* Independent shadow exercises the exact runtime boundary adapter with
 * the already-qualified synthetic owner, never the real daemon slot. */
static struct obs_runtime_owner shadow;
static const struct obs_lease_coordinator zero_coord;
static unsigned int calls;
static enum obs_daemon_boundary_kind first_kind;
static uint64_t first_ap,proof_before,evaluation_before;

void obs_test_lease_seed(void)
{
    assert(!armed);
    first();
    struct obs_decision dec={0};
    for(uint64_t id=1;id<=7;++id) {
        if(id==5) { record(0,4100); record(1,4200); assert(direct(4201)==OBS_REG_CHANGED); }
        if(id==7) { record(0,6400); record(1,6500); assert(direct(6501)==OBS_REG_CHANGED); }
        dec=fixture_evaluate(id*1000,id);
    }
    assert(dec.status==OBS_DEC_WOULD_CONSIDER && dec.sustained_ms==4000 &&
        owner.core.history.used==2 && owner.core.snapshot.snapshot.ready);
    fixture_cursor(7000);
    saved=owner;
    memset(&shadow,0,sizeof(shadow));
    assert(obs_runtime_owner_start(&shadow,OBS_TEST_LEASE_SESSION,g.last_now));
    shadow.coordinator=owner;
    proof_before=g.generation; evaluation_before=g.evaluation_generation;
    calls=0; first_ap=0; armed=true;
}
void obs_test_lease_assert_live(void)
{
    assert(armed && !calls && !memcmp(&owner,&saved,sizeof(owner)));
    assert(shadow.state.serial==1 && !memcmp(&shadow.coordinator,&saved,sizeof(saved)));
}
void obs_fixture_lease_boundary(enum obs_daemon_boundary_kind kind,uint64_t ap)
{
    struct obs_runtime_state state;
    /* Actual daemon state is updated before this independent fixture sink. */
    if(obs_daemon_owner_state(71,&state))
        assert(state.phase==(kind==OBS_DAEMON_BOUNDARY_TERMINAL?OBS_RUNTIME_TERMINAL:OBS_RUNTIME_WAIT_AUTHORITY));
    if(!armed) return;
    if(!calls) { first_kind=kind; first_ap=ap; }
    ++calls;
    if(g.stopped) return;
    /* Deterministic independent fixture clock, never relabel a real RF
     * sample. Real pending is a loss notification, not a new proof. */
    uint64_t now=g.last_now+1;
    assert(obs_runtime_owner_boundary(&shadow,OBS_TEST_LEASE_SESSION,kind,ap,now));
    bool was_ready=g.ready;
    if(kind==OBS_DAEMON_BOUNDARY_PENDING) {
        assert(ap);
        /* No current proof sources may be offered at this boundary.
         * The actual AP capture has already been dropped by local_node. */
        assert(obs_lease_coord_tick(&owner,writer(),now,NULL)==OBS_REG_UNAVAILABLE);
    } else if(kind==OBS_DAEMON_BOUNDARY_REVOKE) {
        assert(!ap);
        assert(obs_lease_coord_invalidate(&owner,writer(),now)==
            (was_ready?OBS_REG_CHANGED:OBS_REG_UNAVAILABLE));
    } else {
        assert(kind==OBS_DAEMON_BOUNDARY_TERMINAL && !ap);
        assert(obs_lease_coord_stop(&owner,writer(),now)==OBS_REG_UNAVAILABLE);
    }
    cleared();
    assert(!g.ready && !g.active.proof.lease_id);
    if(kind==OBS_DAEMON_BOUNDARY_TERMINAL) {
        assert(shadow.state.phase==OBS_RUNTIME_TERMINAL &&
            !memcmp(&shadow.coordinator,&zero_coord,sizeof(zero_coord)));
    } else {
        assert(shadow.state.phase==OBS_RUNTIME_WAIT_AUTHORITY &&
            !memcmp(&shadow.coordinator,&owner,sizeof(owner)));
    }
}
void obs_test_lease_check(enum obs_daemon_boundary_kind kind,uint64_t ap,
    bool terminal,bool finish)
{
    static const struct obs_page empty={0};
    struct obs_page page;
    assert(armed && calls && first_kind==kind && first_ap==ap);
    cleared();
    assert(!g.ready && g.stopped==terminal && owner.core.stopped==terminal);
    if(kind!=OBS_DAEMON_BOUNDARY_TERMINAL)
        assert(g.generation==proof_before+1 && g.evaluation_generation==evaluation_before+1);
    assert(obs_lease_coord_read(&owner,writer(),&cursor,g.last_now,&src,true,&page)==OBS_SNAP_UNAVAILABLE);
    assert(!memcmp(&page,&empty,sizeof(page)));
    if(!terminal) assert(tick(g.last_now)==OBS_REG_UNAVAILABLE);
    if(finish) {
        puts("PASS runtime boundary adapter matches qualified synthetic coordinator revocation");
        armed=false;
    }
}
