/* SPDX-License-Identifier: GPL-2.0-only */
#include "daemon_lifetime.h"
#include "../usteer.h"
#include "../node.h"
#include <string.h>
#include <time.h>

/* Test executable only; never compiled into either daemon target.
 * This sink observes actual synchronous lifetime invalidation boundaries.
 * It does not provide authority, schedule work, or retain a daemon pointer. */
#ifdef USTEER_OBSERVER_BOUNDARY_FIXTURE
extern void obs_fixture_boundary(void);
extern void obs_fixture_lease_boundary(enum obs_daemon_boundary_kind kind,uint64_t ap);
#define FIXTURE_BOUNDARY() obs_fixture_boundary()
#define LEASE_BOUNDARY(kind,ap) obs_fixture_lease_boundary((kind),(ap))
#else
#define FIXTURE_BOUNDARY() ((void)0)
#define LEASE_BOUNDARY(kind,ap) ((void)(ap))
#endif

static struct obs_lifetime life;
static struct obs_runtime_owner runtime_owner;
static uint64_t receipt_clock(void);
static void owner_boundary(enum obs_daemon_boundary_kind kind,uint64_t ap)
{
    /* Single event-loop writer; no user callbacks or RPC in the owner.
     * Update the real owner BEFORE the optional independent test sink. */
    (void)obs_runtime_owner_boundary(&runtime_owner,life.session,kind,ap,receipt_clock());
    LEASE_BOUNDARY(kind,ap);
}
bool obs_daemon_owner_state(uint64_t session,struct obs_runtime_state *out)
{
    return obs_runtime_owner_state(&runtime_owner,session,out);
}
void obs_daemon_capture_pending(uint64_t ap)
{
    if (obs_daemon_ready())
        owner_boundary(OBS_DAEMON_BOUNDARY_PENDING,ap);
}
void obs_daemon_discovery_lost(void)
{
    if (!obs_daemon_ready()) return;
    owner_boundary(OBS_DAEMON_BOUNDARY_REVOKE,0);
    FIXTURE_BOUNDARY();
}

static uint64_t revision, gap_token;
static bool enabled, terminated;
/* Indexed by the bounded lifetime table, not per arbitrary legacy object.
 * Slots are wiped at entry removal, association transition and global gap. */
static struct obs_uplink_capture uplink[OBS_LIFE_ENTRY_MAX];
static uint64_t uplink_serial, uplink_last_ms;
static struct obs_downlink_capture downlink[OBS_DOWNLINK_CAPTURE_MAX];
static uint64_t downlink_serial, downlink_last_ms;
typedef char downlink_budget_check[sizeof(downlink)<=12u*1024u?1:-1];
typedef char uplink_budget_check[sizeof(uplink)<=8u*1024u?1:-1];

static int entry_slot(uint64_t id)
{
    if (id)
        for (unsigned int i=0;i<OBS_LIFE_ENTRY_MAX;++i)
            if (life.entries[i].id==id) return (int)i;
    return -1;
}
static void uplink_drop(uint64_t id)
{
    int i=entry_slot(id);
    if (i>=0) memset(&uplink[i],0,sizeof(uplink[i]));
}
static uint64_t receipt_clock(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC,&ts) || ts.tv_sec<0 ||
        ts.tv_nsec<0 || ts.tv_nsec>=1000000000L ||
        (uint64_t)ts.tv_sec>(UINT64_MAX-999)/1000) return 0;
    return (uint64_t)ts.tv_sec*1000+ts.tv_nsec/1000000;
}

bool obs_daemon_ready(void)
{
    return enabled && !life.blocked;
}
void obs_daemon_fault(void)
{
    if (enabled) {
        life.blocked = true;
        memset(uplink,0,sizeof(uplink));
        memset(downlink,0,sizeof(downlink));
        obs_daemon_scope_boundary();
        owner_boundary(OBS_DAEMON_BOUNDARY_TERMINAL,0);
        FIXTURE_BOUNDARY();
    }
}
void obs_daemon_config_changed(void)
{
    if (!obs_daemon_ready()) return;
    obs_daemon_scope_boundary();
    memset(uplink,0,sizeof(uplink));
    memset(downlink,0,sizeof(downlink));
    owner_boundary(OBS_DAEMON_BOUNDARY_REVOKE,0);
    FIXTURE_BOUNDARY();
}
static void advance(void)
{
    if (!obs_daemon_ready())
        return;
    if (revision == UINT64_MAX)
        obs_daemon_fault();
    else {
        ++revision;
        /* Every previous downlink record is revision-fenced anyway.
         * Erase synchronously; do not retain stale report identifiers. */
        memset(downlink,0,sizeof(downlink));
        owner_boundary(OBS_DAEMON_BOUNDARY_REVOKE,0);
        FIXTURE_BOUNDARY();
    }
}
bool obs_daemon_start(uint64_t session)
{
    /* No retroactive attachment to objects which lack allocation evidence. */
    if (terminated || !avl_is_empty(&stations) || !avl_is_empty(&local_nodes) ||
        obs_life_init(&life, session) != OBS_LIFE_OK)
        return false;
    if (!obs_runtime_owner_start(&runtime_owner,session,receipt_clock())) {
        life.blocked = true;
        terminated = true;
        return false;
    }
    revision = gap_token = 1;
    enabled = true;
    return true;
}
void obs_daemon_stop(void)
{
    enabled = false;
    terminated = true;
    obs_daemon_scope_boundary();
    life.blocked = true;
    memset(life.aps, 0, sizeof(life.aps));
    memset(life.clients, 0, sizeof(life.clients));
    memset(life.entries, 0, sizeof(life.entries));
    memset(uplink,0,sizeof(uplink));
    memset(downlink,0,sizeof(downlink));
    owner_boundary(OBS_DAEMON_BOUNDARY_TERMINAL,0);
    FIXTURE_BOUNDARY();
    /* Keep session and high watermark; this process cannot re-enable. */
}
uint64_t obs_daemon_session(void)
{
    return obs_daemon_ready() ? life.session : 0;
}
uint64_t obs_daemon_revision(void)
{
    return obs_daemon_ready() ? revision : 0;
}
uint64_t obs_daemon_gap_token(void)
{
    return obs_daemon_ready() ? gap_token : 0;
}
void obs_daemon_gap(void)
{
    if (!obs_daemon_ready())
        return;
    obs_daemon_scope_boundary();
    memset(uplink,0,sizeof(uplink));
    memset(downlink,0,sizeof(downlink));
    /* Unknown continuity: never carry an epoch across a coverage gap.
     * Global conservative fence, bounded by fixed ledger capacity. */
    for (unsigned int i = 0; i < OBS_LIFE_ENTRY_MAX; ++i)
        life.entries[i].epoch = 0;
    if (gap_token == UINT64_MAX) {
        obs_daemon_fault();
        return;
    }
    ++gap_token;
    advance();
}
static void changed(enum obs_life_status st)
{
    if (st == OBS_LIFE_CHANGED)
        advance();
    else if (st != OBS_LIFE_OK)
        obs_daemon_fault();
}
void obs_daemon_create(enum obs_life_kind kind, uint64_t *id)
{
    if (obs_daemon_ready()) {
        changed(obs_life_create(&life, kind, id));
        if (kind == OBS_LIFE_AP)
            obs_daemon_gap(); /* new topology membership fences existing captures */
    }
}
void obs_daemon_remove(enum obs_life_kind kind, uint64_t *id)
{
    if (obs_daemon_ready())
        changed(obs_life_remove(&life, kind, *id));
    *id = 0;
}
void obs_daemon_entry_create(uint64_t ap, uint64_t client, uint64_t *id)
{
    if (obs_daemon_ready())
        changed(obs_life_entry_create(&life, ap, client, id));
}
void obs_daemon_entry_remove(uint64_t *id)
{
    uplink_drop(*id);
    if (obs_daemon_ready())
        changed(obs_life_entry_remove(&life, *id));
    *id = 0;
}
void obs_daemon_disconnect(uint64_t id)
{
    uint64_t epoch;
    uplink_drop(id);
    if (obs_daemon_ready())
        changed(obs_life_associated(&life, id, false, &epoch));
}
bool obs_daemon_read(uint64_t session, uint64_t id, struct obs_life_entry *out)
{
    if (!out)
        return false;
    memset(out, 0, sizeof(*out));
    return obs_daemon_ready() &&
        obs_life_read(&life, session, id, out) == OBS_LIFE_OK;
}
bool obs_daemon_settled(uint64_t ap, const uint64_t *ids, unsigned int count)
{
    bool known_ap = false;
    bool selected[OBS_LIFE_ENTRY_MAX] = {false};
    unsigned int new_epochs = 0;
    if (!obs_daemon_ready())
        return false;
    if (!ap || count > OBS_LIFE_ENTRY_MAX || (count && !ids))
        goto invalid;
    for (unsigned int i = 0; i < OBS_LIFE_AP_MAX; ++i)
        if (life.aps[i] == ap)
            known_ap = true;
    if (!known_ap)
        goto invalid;
    /* Validate the entire bounded set before awarding any epoch. */
    for (unsigned int i = 0; i < count; ++i) {
        bool found = false;
        for (unsigned int j = 0; j < OBS_LIFE_ENTRY_MAX; ++j) {
            const struct obs_life_entry *e = &life.entries[j];
            if (!ids[i] || e->id != ids[i])
                continue;
            if (selected[j] || e->ap != ap)
                goto invalid;
            selected[j] = true;
            if (!e->epoch)
                ++new_epochs;
            found = true;
            break;
        }
        if (!found)
            goto invalid;
    }
    if (UINT64_MAX - life.high < new_epochs) {
        obs_daemon_fault();
        return false;
    }
    for (unsigned int j = 0; j < OBS_LIFE_ENTRY_MAX; ++j) {
        const struct obs_life_entry *e = &life.entries[j];
        uint64_t epoch;
        if (!e->id || e->ap != ap)
            continue;
        enum obs_life_status st=obs_life_associated(&life, e->id, selected[j], &epoch);
        if(st==OBS_LIFE_CHANGED) memset(&uplink[j],0,sizeof(uplink[j]));
        changed(st);
        if (!obs_daemon_ready())
            return false;
    }
    return true;
invalid:
    obs_daemon_gap();
    return false;
}

static bool uplink_context(const struct sta_info *si, const struct obs_life_entry *e)
{
    return obs_daemon_ready() && si && si->node && si->sta &&
        si->node->type==NODE_TYPE_LOCAL && !si->node->disabled &&
        si->connected==STA_CONNECTED && e->id && e->epoch &&
        obs_daemon_collection_ready(e->ap) &&
        e->id==si->observer_id && e->ap==si->node->observer_id &&
        e->client==si->sta->observer_id && si->node->telemetry_context &&
        si->node->telemetry_context!=UINT64_MAX && si->node->freq>0;
}
void obs_daemon_uplink_capture(const struct sta_info *si, int source_freq)
{
    if (!obs_daemon_ready() || !si || !si->node ||
        si->node->type!=NODE_TYPE_LOCAL) return;
    int i=entry_slot(si->observer_id);
    if(i<0) return;
    /* A new accepted legacy sample supersedes the prior binding even
     * when the new capture is unbound (e.g. reconciliation in progress). */
    struct obs_uplink_capture *x=&uplink[i];
    memset(x,0,sizeof(*x));
    const struct obs_life_entry *e=&life.entries[i];
    if(!uplink_context(si,e) || source_freq!=si->node->freq) return;
    const struct usteer_uplink_sample *s=&si->uplink;
    if((s->source!=UPLINK_SOURCE_AP_EVENT && s->source!=UPLINK_SOURCE_NL80211_AVG) ||
        s->signal_dbm < -127 || s->signal_dbm>=0 || !s->collected_ms) return;
    uint64_t now=receipt_clock();
    if(!now || now<uplink_last_ms || uplink_serial==UINT64_MAX) {
        obs_daemon_fault(); return;
    }
    uplink_last_ms=now;
    if(now<s->collected_ms || now-s->collected_ms>=OBS_UPLINK_CAPTURE_TTL_MS) return;
    *x=(struct obs_uplink_capture){
        .session=life.session,.gap=gap_token,.revision=revision,
        .config=usteer_policy_config_generation,.capture_id=++uplink_serial,
        .entry=e->id,.client=e->client,.ap=e->ap,.epoch=e->epoch,
        .legacy_epoch=si->association_epoch,.context=si->node->telemetry_context,
        .collected_ms=s->collected_ms,.receipt_ms=now,
        .frequency=si->node->freq,.signal=s->signal_dbm,.source=s->source};
}
bool obs_daemon_uplink_read(const struct sta_info *si,uint64_t now,
    struct obs_uplink_capture *out)
{
    if(!out) return false;
    memset(out,0,sizeof(*out));
    if(!obs_daemon_ready() || !si) return false;
    int i=entry_slot(si->observer_id);
    if(i<0 || !uplink_context(si,&life.entries[i])) return false;
    const struct obs_life_entry *e=&life.entries[i];
    const struct obs_uplink_capture *x=&uplink[i];
    if(!x->capture_id || x->session!=life.session || x->gap!=gap_token ||
        x->revision!=revision || x->config!=usteer_policy_config_generation ||
        x->entry!=e->id || x->client!=e->client || x->ap!=e->ap || x->epoch!=e->epoch ||
        x->legacy_epoch!=si->association_epoch || x->context!=si->node->telemetry_context ||
        x->frequency!=si->node->freq || x->source!=(int)si->uplink.source ||
        x->signal!=si->uplink.signal_dbm || x->collected_ms!=si->uplink.collected_ms ||
        now<uplink_last_ms || now<x->receipt_ms || now<x->collected_ms ||
        now-x->collected_ms>=OBS_UPLINK_CAPTURE_TTL_MS) return false;
    *out=*x; return true;
}

static struct obs_downlink_capture *downlink_find(uint64_t client,uint64_t target,unsigned int source)
{
    if(!client || !target) return NULL;
    for(unsigned int i=0;i<OBS_DOWNLINK_CAPTURE_MAX;++i)
        if(downlink[i].capture_id && downlink[i].client==client &&
           downlink[i].target==target && downlink[i].source==source) return &downlink[i];
    return NULL;
}
void obs_daemon_downlink_forget(const struct usteer_measurement_report *mr)
{
    if(!mr || !mr->sta || !mr->node) return;
    for(unsigned int i=0;i<MEAS_SOURCE_COUNT;++i) {
        struct obs_downlink_capture *x=downlink_find(mr->sta->observer_id,mr->node->observer_id,i);
        if(x) memset(x,0,sizeof(*x));
    }
}
/* Unique nonzero BSSID among the bounded tracked local AP objects.
 * The name/path and BSSID are not copied into Observer state. */
static bool downlink_node(const struct usteer_node *want)
{
    static const uint8_t zero[6]={0};
    if(!want || want->type!=NODE_TYPE_LOCAL || want->disabled ||
        !want->observer_id || !want->telemetry_context ||
        want->telemetry_context==UINT64_MAX || want->freq<=0 ||
        !memcmp(want->bssid,zero,sizeof(zero))) return false;
    unsigned int matches=0,n=0; bool found=false,tracked=false;
    for(unsigned int i=0;i<OBS_LIFE_AP_MAX;++i)
        if(life.aps[i]==want->observer_id) tracked=true;
    if(!tracked) return false;
    struct usteer_node *node;
    avl_for_each_element(&local_nodes,node,avl) {
        if(++n>OBS_LIFE_AP_MAX) return false;
        if(!memcmp(node->bssid,want->bssid,sizeof(zero))) {
            ++matches;
            if(node==want) found=true;
        }
    }
    return found && matches==1;
}
static bool downlink_context(const struct usteer_measurement_report *mr,
    const struct sta_info *si,unsigned int source,int slot)
{
    if(!mr || !si || slot<0 || source>=MEAS_SOURCE_COUNT ||
        si->sta!=mr->sta || !uplink_context(si,&life.entries[slot]) ||
        !downlink_node(si->node) || !downlink_node(mr->node)) return false;
    const struct usteer_telemetry_sample *s=&mr->samples[source];
    return s->present && s->receiver_connected_at_receive && !s->association_invalidated &&
        s->association_epoch==si->association_epoch &&
        s->receiver_context==si->node->telemetry_context &&
        s->target_context==mr->node->telemetry_context &&
        s->receiver_freq==si->node->freq && s->freq==mr->node->freq &&
        !memcmp(s->receiver_bssid,si->node->bssid,6) &&
        !memcmp(s->target_bssid,mr->node->bssid,6) &&
        (source!=MEAS_SOURCE_LINK || si->node==mr->node);
}
void obs_daemon_downlink_capture(const struct usteer_measurement_report *mr,
    const struct sta_info *si,unsigned int source)
{
    if(!obs_daemon_ready() || !mr || !mr->sta || !mr->node || source>=MEAS_SOURCE_COUNT) return;
    struct obs_downlink_capture *x=downlink_find(mr->sta->observer_id,mr->node->observer_id,source);
    /* A newly accepted but unbound report supersedes the old provenance. */
    if(x) memset(x,0,sizeof(*x));
    int i=si?entry_slot(si->observer_id):-1;
    if(!downlink_context(mr,si,source,i)) return;
    const struct usteer_telemetry_sample *s=&mr->samples[source];
    if(!s->received_ms || s->possible_repeat) return;
    uint64_t now=receipt_clock();
    if(!now || now<downlink_last_ms || downlink_serial==UINT64_MAX) {
        obs_daemon_fault(); return;
    }
    downlink_last_ms=now;
    if(now<s->received_ms || now-s->received_ms>=OBS_DOWNLINK_CAPTURE_TTL_MS) return;
    if(!x) {
        for(unsigned int j=0;j<OBS_DOWNLINK_CAPTURE_MAX;++j)
            if(!downlink[j].capture_id ||
                (now>=downlink[j].received_ms &&
                 now-downlink[j].received_ms>=OBS_DOWNLINK_CAPTURE_TTL_MS)) {
                x=&downlink[j]; break;
            }
    }
    if(!x) return; /* no eviction of valid existing provenance, no legacy impact */
    const struct obs_life_entry *e=&life.entries[i];
    *x=(struct obs_downlink_capture){
        .session=life.session,.gap=gap_token,.revision=revision,
        .config=usteer_policy_config_generation,.capture_id=++downlink_serial,
        .entry=e->id,.client=e->client,.receiver=e->ap,.target=mr->node->observer_id,
        .epoch=e->epoch,.legacy_epoch=si->association_epoch,
        .receiver_context=si->node->telemetry_context,.target_context=mr->node->telemetry_context,
        .received_ms=s->received_ms,.receipt_ms=now,.receiver_freq=s->receiver_freq,
        .target_freq=s->freq,.source=source,.rcpi=s->rcpi,.rsni=s->rsni};
}
bool obs_daemon_downlink_bound(const struct usteer_measurement_report *mr,
    const struct sta_info *si,unsigned int source,uint64_t now,struct obs_downlink_capture *out)
{
    if(!out) return false;
    memset(out,0,sizeof(*out));
    if(!obs_daemon_ready() || !mr || !si) return false;
    int i=entry_slot(si->observer_id);
    if(!downlink_context(mr,si,source,i)) return false;
    const struct obs_life_entry *e=&life.entries[i];
    const struct usteer_telemetry_sample *s=&mr->samples[source];
    const struct obs_downlink_capture *x=downlink_find(e->client,mr->node->observer_id,source);
    if(!x || x->session!=life.session || x->gap!=gap_token || x->revision!=revision ||
        x->config!=usteer_policy_config_generation || x->entry!=e->id ||
        x->client!=e->client || x->receiver!=e->ap || x->epoch!=e->epoch ||
        x->legacy_epoch!=si->association_epoch || x->receiver_context!=s->receiver_context ||
        x->target_context!=s->target_context || x->receiver_freq!=s->receiver_freq ||
        x->target_freq!=s->freq || x->received_ms!=s->received_ms ||
        x->rcpi!=s->rcpi || x->rsni!=s->rsni || now<downlink_last_ms ||
        now<x->receipt_ms || now<x->received_ms ||
        now-x->received_ms>=OBS_DOWNLINK_CAPTURE_TTL_MS) return false;
    *out=*x; return true;
}
