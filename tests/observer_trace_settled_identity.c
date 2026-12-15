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
struct legacy_binding {
    uintptr_t entry,client,ap;
    uint64_t epoch,context;
};
static struct legacy_binding legacy(struct sta_info *s)
{
    assert(s && s->connected==STA_CONNECTED && s->node->n_assoc==1);
    return (struct legacy_binding){(uintptr_t)s,(uintptr_t)s->sta,(uintptr_t)s->node,
        s->association_epoch,s->node->telemetry_context};
}
static bool same_legacy(struct legacy_binding a,struct legacy_binding b)
{
    return a.entry==b.entry && a.client==b.client && a.ap==b.ap &&
        a.epoch==b.epoch && a.context==b.context;
}
static struct legacy_binding initial[2];
static unsigned seen;
#ifdef USTEER_OBSERVER_LAB
static struct obs_life_entry old[2];
static uint64_t old_gap,failed_gap;
static bool same_ids(struct obs_life_entry a,struct obs_life_entry b)
{
    return a.id==b.id && a.ap==b.ap && a.client==b.client;
}
#endif
int __wrap_usteer_ubus_bss_transition_request(BTM_ARGS)
{
    const char *mode=getenv("OBSERVER_DAEMON_REENTRY");
    assert(mode && (!strcmp(mode,"ok") || !strcmp(mode,"error")));
    bool first=token==9;
#ifdef USTEER_OBSERVER_LAB
    bool ok=!strcmp(mode,"ok");
#endif
    assert((first && seen==0) || (token==10 && seen==1));
    ++seen;
    assert(!disassoc && !timer && abridged && !target);
    struct sta_info *before[2]={entry(mac_a,"hostapd.synthetic-a"),entry(mac_b,"hostapd.synthetic-b")};
    assert(si==before[0] && queue_count(si)==1);
    struct legacy_binding saved[2]={legacy(before[0]),legacy(before[1])};
    if(first) memcpy(initial,saved,sizeof(initial));
    else for(unsigned i=0;i<2;i++) assert(same_legacy(initial[i],saved[i]));
#ifdef USTEER_OBSERVER_LAB
    bool ready=obs_daemon_ready();
    struct obs_life_entry pre[2]={{0}};
    uint64_t gap=obs_daemon_gap_token();
    if(ready) {
        assert(gap);
        for(unsigned i=0;i<2;i++) {
            pre[i]=binding(before[i]);assert(pre[i].epoch);
            /* B is pending at token9, settled by token10. */
            assert(obs_daemon_collection_ready(pre[i].ap)==(!first || i==0));
        }
        assert(pre[0].id!=pre[1].id && pre[0].client!=pre[1].client &&
            pre[0].ap!=pre[1].ap && pre[0].epoch!=pre[1].epoch);
        if(first) { memcpy(old,pre,sizeof(old));old_gap=gap; }
        else {
            assert(gap==(ok?old_gap:failed_gap));
            for(unsigned i=0;i<2;i++) {
                assert(same_ids(old[i],pre[i]));
                assert(ok?old[i].epoch==pre[i].epoch:old[i].epoch<pre[i].epoch);
            }
        }
    }
#endif
    int rc=__real_usteer_ubus_bss_transition_request(si,token,disassoc,timer,abridged,validity,target);
    struct sta_info *after[2]={entry(mac_a,"hostapd.synthetic-a"),entry(mac_b,"hostapd.synthetic-b")};
    assert(!rc && after[0] && queue_count(after[0])==1);
    for(unsigned i=0;i<2;i++) assert(same_legacy(saved[i],legacy(after[i])));
#ifdef USTEER_OBSERVER_LAB
    assert(ready==obs_daemon_ready());
    if(ready) {
        uint64_t end_gap=obs_daemon_gap_token();
        assert(first && !ok ? end_gap>gap : end_gap==gap);
        if(first && !ok) failed_gap=end_gap;
        for(unsigned i=0;i<2;i++) {
            struct obs_life_entry post=binding(after[i]);
            assert(same_ids(pre[i],post));
            assert(post.epoch==(first && !ok?0:pre[i].epoch));
            assert(obs_daemon_collection_ready(post.ap));
        }
        fprintf(stderr,"STABLE OWNER WAIT_AUTHORITY token=%u private=%s gap=%s\n",
            token,first?(ok?"preserved":"revoked"):(ok?"preserved":"new"),first&&!ok?"advanced":"unchanged");
    }
#endif
    fprintf(stderr,"STABLE IDENTITY token=%u A=stable B=stable queue=1\n",token);
    return rc;
}
