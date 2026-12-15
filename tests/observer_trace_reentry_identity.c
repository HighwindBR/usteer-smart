/* SPDX-License-Identifier: GPL-2.0-only */
/* Test-only link wrapper, exact already-built daemon objects. Read-only
 * inspection of synthetic identities, no RPC, capture or authority grant. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "usteer.h"
#include "node.h"
#ifdef USTEER_OBSERVER_LAB
#include "observer/daemon_lifetime.h"
#endif
#define BTM_ARGS struct sta_info *si,uint8_t token,bool disassoc,uint32_t timer,bool abridged,uint8_t validity,struct usteer_node *target
int __real_usteer_ubus_bss_transition_request(BTM_ARGS);
int __wrap_usteer_ubus_bss_transition_request(BTM_ARGS);
static const uint8_t mac_a[]={2,0,0,0,0,1},mac_b[]={2,0,0,0,0,2};
static struct sta_info *entry(const uint8_t *addr,const char *name)
{
    struct sta *s=usteer_sta_get(addr,false);
    struct usteer_node *node;
    if(!s) return NULL;
    for_each_local_node(node) {
        if(!strcmp(usteer_node_name(node),name))
            return usteer_sta_info_get(s,node,NULL);
    }
    return NULL;
}
static unsigned queue_count(struct sta_info *si)
{
    struct usteer_local_node *ln=container_of(si->node,struct usteer_local_node,node);
    struct list_head *pos;
    unsigned n=0;
    list_for_each(pos,&ln->bss_tm_queries) ++n;
    return n;
}
#ifdef USTEER_OBSERVER_LAB
static struct obs_life_entry binding(struct sta_info *si)
{
    struct obs_life_entry e;
    struct obs_runtime_state st;
    uint64_t session=obs_daemon_session();
    assert(session && obs_daemon_owner_state(session,&st) &&
        st.phase==OBS_RUNTIME_WAIT_AUTHORITY);
    assert(obs_daemon_read(session,si->observer_id,&e));
    assert(e.id==si->observer_id && e.client==si->sta->observer_id &&
        e.ap==si->node->observer_id);
    return e;
}
#endif
int __wrap_usteer_ubus_bss_transition_request(BTM_ARGS)
{
    const char *mode=getenv("OBSERVER_DAEMON_REENTRY");
    assert(mode && (!strcmp(mode,"ok") || !strcmp(mode,"error")));
    bool ok=!strcmp(mode,"ok");
    assert((token==9 || token==10) && !disassoc && !timer && abridged && !target);
    assert(si==entry(mac_a,"hostapd.synthetic-a") && si->connected==STA_CONNECTED);
    assert(queue_count(si)==1 && si->node->n_assoc==1);
    struct sta_info *before_b=entry(mac_b,"hostapd.synthetic-b");
    assert((before_b!=NULL)==(ok && token==10));
    uint64_t epoch=si->association_epoch,context=si->node->telemetry_context;
    uintptr_t addr=(uintptr_t)si,sta=(uintptr_t)si->sta,node=(uintptr_t)si->node;
#ifdef USTEER_OBSERVER_LAB
    bool ready=obs_daemon_ready();
    struct obs_life_entry a={0};
    uint64_t gap=obs_daemon_gap_token();
    if(ready) {
        a=binding(si);
        /* Initial get_status changed frequency/channel/SSID context after
         * A's census. Its old continuity epoch must not survive startup. */
        assert(gap && !a.epoch);
    }
#endif
    int rc=__real_usteer_ubus_bss_transition_request(si,token,disassoc,timer,abridged,validity,target);
    struct sta_info *after=entry(mac_a,"hostapd.synthetic-a");
    assert(!rc && after && (uintptr_t)after==addr && (uintptr_t)after->sta==sta &&
        (uintptr_t)after->node==node && after->connected==STA_CONNECTED &&
        after->association_epoch==epoch && after->node->telemetry_context==context &&
        after->node->n_assoc==1 && queue_count(after)==1);
    struct sta_info *b=entry(mac_b,"hostapd.synthetic-b");
    assert((b!=NULL)==ok);
    if(b) assert(b->connected==STA_CONNECTED && b->node->n_assoc==1);
    if(token==10 && b) assert(b==before_b);
#ifdef USTEER_OBSERVER_LAB
    assert(ready==obs_daemon_ready());
    if(ready) {
        struct obs_life_entry current=binding(after);
        assert(!memcmp(&a,&current,sizeof(a)) && !current.epoch);
        /* Initial B DATA changes frequency context, invalidating its
         * outstanding proof; error STATUS must also trigger a gap.
         * Neither is permission to award a settled epoch. */
        assert(token==9 ? obs_daemon_gap_token()>gap : obs_daemon_gap_token()==gap);
        if(b) {
            struct obs_life_entry be=binding(b);
            assert(be.id!=a.id && be.client!=a.client && be.ap!=a.ap && !be.epoch);
        }
        fprintf(stderr,"REENTRY OWNER WAIT_AUTHORITY token=%u\n",token);
    }
#endif
    fprintf(stderr,"REENTRY IDENTITY token=%u A=stable B=%s queue=1\n",token,b?"associated":"absent");
    return rc;
}
