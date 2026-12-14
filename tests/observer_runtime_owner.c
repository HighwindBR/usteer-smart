/* SPDX-License-Identifier: GPL-2.0-only */
#include "../observer/runtime_owner.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static struct obs_runtime_owner o,saved;
static const struct obs_runtime_owner zero;
static const struct obs_runtime_state empty;
static void reset(void) { o=zero; }
int main(void)
{
    struct obs_runtime_state state;
    assert(!obs_runtime_owner_state(&o,71,&state) && !memcmp(&state,&empty,sizeof(state)));
    assert(!obs_runtime_owner_start(&o,0,1));
    assert(obs_runtime_owner_start(&o,71,100));
    assert(obs_runtime_owner_state(&o,71,&state) && state.phase==OBS_RUNTIME_WAIT_AUTHORITY &&
        state.serial==1 && state.last_ms==100);
    assert(!memcmp(&o.coordinator,&zero.coordinator,sizeof(o.coordinator)));
    saved=o;
    assert(!obs_runtime_owner_start(&o,72,101));
    assert(!obs_runtime_owner_boundary(&o,72,OBS_DAEMON_BOUNDARY_TERMINAL,0,101));
    assert(!obs_runtime_owner_state(&o,72,&state) && !memcmp(&state,&empty,sizeof(state)));
    assert(!memcmp(&o,&saved,sizeof(o)));
    puts("PASS runtime owner exact session and stale identity without authority");
    assert(obs_runtime_owner_boundary(&o,71,OBS_DAEMON_BOUNDARY_PENDING,1,101));
    assert(obs_runtime_owner_boundary(&o,71,OBS_DAEMON_BOUNDARY_PENDING,2,101));
    assert(obs_runtime_owner_boundary(&o,71,OBS_DAEMON_BOUNDARY_REVOKE,0,102));
    assert(obs_runtime_owner_state(&o,71,&state) && state.serial==4 &&
        state.phase==OBS_RUNTIME_WAIT_AUTHORITY && state.last_ms==102);
    assert(!memcmp(&o.coordinator,&zero.coordinator,sizeof(o.coordinator)));
    puts("PASS overlapping pending and revoke boundaries cannot grant runtime authority");
    assert(obs_runtime_owner_boundary(&o,71,OBS_DAEMON_BOUNDARY_TERMINAL,0,103));
    saved=o;
    assert(obs_runtime_owner_boundary(&o,71,OBS_DAEMON_BOUNDARY_TERMINAL,0,104));
    assert(!obs_runtime_owner_boundary(&o,71,OBS_DAEMON_BOUNDARY_PENDING,1,105));
    assert(!obs_runtime_owner_start(&o,72,105) && !memcmp(&o,&saved,sizeof(o)));
    assert(obs_runtime_owner_state(&o,71,&state) && state.phase==OBS_RUNTIME_TERMINAL);
    puts("PASS runtime terminal idempotent and prevents reattachment");
    reset();
    assert(obs_runtime_owner_boundary(&o,0,OBS_DAEMON_BOUNDARY_TERMINAL,0,0));
    assert(!obs_runtime_owner_start(&o,71,100));
    puts("PASS runtime stop before start is terminal");
    reset(); assert(!obs_runtime_owner_start(&o,71,0) && o.state.phase==OBS_RUNTIME_TERMINAL);
    reset(); assert(obs_runtime_owner_start(&o,71,100));
    assert(!obs_runtime_owner_boundary(&o,71,OBS_DAEMON_BOUNDARY_REVOKE,0,99));
    assert(o.state.phase==OBS_RUNTIME_TERMINAL);
    reset(); assert(obs_runtime_owner_start(&o,71,100));
    assert(!obs_runtime_owner_boundary(&o,71,OBS_DAEMON_BOUNDARY_PENDING,0,101));
    assert(o.state.phase==OBS_RUNTIME_TERMINAL);
    reset(); assert(obs_runtime_owner_start(&o,71,100)); o.state.serial=UINT64_MAX;
    assert(!obs_runtime_owner_boundary(&o,71,OBS_DAEMON_BOUNDARY_REVOKE,0,101));
    assert(o.state.phase==OBS_RUNTIME_TERMINAL && o.state.serial==UINT64_MAX);
    puts("PASS runtime invalid clock boundary shape and serial exhaustion fail terminally");
    printf("PASS size runtime_owner=%zu\n",sizeof(o));
    return 0;
}
