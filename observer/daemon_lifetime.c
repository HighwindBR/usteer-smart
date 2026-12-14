/* SPDX-License-Identifier: GPL-2.0-only */
#include "daemon_lifetime.h"
#include "../usteer.h"
#include "../node.h"
#include <string.h>
#include <time.h>

static struct obs_lifetime life;
static uint64_t revision, gap_token;
static bool enabled, terminated;
/* Indexed by the bounded lifetime table, not per arbitrary legacy object.
 * Slots are wiped at entry removal, association transition and global gap. */
static struct obs_uplink_capture uplink[OBS_LIFE_ENTRY_MAX];
static uint64_t uplink_serial, uplink_last_ms;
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
        obs_daemon_scope_boundary();
    }
}
static void advance(void)
{
    if (!obs_daemon_ready())
        return;
    if (revision == UINT64_MAX)
        obs_daemon_fault();
    else
        ++revision;
}
bool obs_daemon_start(uint64_t session)
{
    /* No retroactive attachment to objects which lack allocation evidence. */
    if (terminated || !avl_is_empty(&stations) || !avl_is_empty(&local_nodes) ||
        obs_life_init(&life, session) != OBS_LIFE_OK)
        return false;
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
