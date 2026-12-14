/* SPDX-License-Identifier: GPL-2.0-only */
#include "daemon_lifetime.h"
#include "../usteer.h"
#include "../node.h"
#include <string.h>

static struct obs_lifetime life;
static uint64_t revision, gap_token;
static bool enabled, terminated;

bool obs_daemon_ready(void)
{
    return enabled && !life.blocked;
}
void obs_daemon_fault(void)
{
    if (enabled) {
        life.blocked = true;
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
    if (obs_daemon_ready())
        changed(obs_life_entry_remove(&life, *id));
    *id = 0;
}
void obs_daemon_disconnect(uint64_t id)
{
    uint64_t epoch;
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
        changed(obs_life_associated(&life, e->id, selected[j], &epoch));
        if (!obs_daemon_ready())
            return false;
    }
    return true;
invalid:
    obs_daemon_gap();
    return false;
}
