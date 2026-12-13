/* SPDX-License-Identifier: GPL-2.0-only */
#include "completed.h"
#include <string.h>

typedef char completed_budget_check[sizeof(struct obs_completed_pool) <= OBS_COMPLETED_BUDGET ? 1 : -1];
static bool valid(struct obs_completed_fence f)
{
    return f.session && f.ap && f.context && f.context != UINT64_MAX &&
        f.gap && f.revision && f.peer && f.frequency > 0;
}
static bool same(struct obs_completed_fence a, struct obs_completed_fence b)
{
    return a.session == b.session && a.ap == b.ap && a.context == b.context &&
        a.config == b.config && a.gap == b.gap && a.revision == b.revision &&
        a.peer == b.peer && a.frequency == b.frequency;
}
static struct obs_completed_ap *find(struct obs_completed_pool *p, uint64_t ap)
{
    if (ap)
        for (unsigned int i = 0; i < OBS_LIFE_AP_MAX; ++i)
            if (p->slots[i].fence.ap == ap)
                return &p->slots[i];
    return NULL;
}
static void drop(struct obs_completed_ap *s)
{
    uint64_t ap = s->fence.ap, ticket = s->request_ticket;
    memset(s, 0, sizeof(*s));
    s->fence.ap = ap;
    s->request_ticket = ticket;
}
void obs_completed_drop(struct obs_completed_pool *p, uint64_t ap)
{
    struct obs_completed_ap *s = find(p, ap);
    if (s)
        drop(s);
}
void obs_completed_forget(struct obs_completed_pool *p, uint64_t ap)
{
    struct obs_completed_ap *s = find(p, ap);
    if (s)
        memset(s, 0, sizeof(*s));
}
void obs_completed_clear(struct obs_completed_pool *p)
{
    memset(p->slots, 0, sizeof(p->slots));
    /* terminal teardown only, no same-session reactivation */
    p->blocked = true;
}
bool obs_completed_record(struct obs_completed_pool *p, const struct obs_req_stage *s,
    struct obs_completed_fence f, uint64_t now, const struct obs_life_entry *rows)
{
    if (p->blocked || !s || !valid(f) || !s->ticket ||
        (p->session && p->session != f.session))
        return false;
    struct obs_completed_ap *slot = find(p, f.ap);
    if (slot && s->ticket <= slot->request_ticket)
        return false; /* stale writer cannot overwrite a newer record */
    if (!slot)
        for (unsigned int i = 0; i < OBS_LIFE_AP_MAX; ++i)
            if (!p->slots[i].fence.ap) {
                slot = &p->slots[i];
                break;
            }
    if (!slot)
        return false;
    if (!now || now < p->last_ms) {
        p->blocked = true;
        return false;
    }
    p->session = f.session;
    p->last_ms = now;
    drop(slot);
    slot->fence.ap = f.ap;
    slot->request_ticket = s->ticket;
    if (!s->seen || !s->staged || s->bad || !s->revision || s->revision > f.revision ||
        s->binding.session != f.session || s->binding.ap != f.ap ||
        s->binding.context != f.context || s->binding.config != f.config ||
        s->binding.gap != f.gap || s->binding.peer != f.peer ||
        !s->issued_ms || s->captured_ms < s->issued_ms || now < s->captured_ms ||
        now - s->issued_ms >= OBS_REQ_TTL_MS || s->count > OBS_COMPLETED_ROWS ||
        (s->count && !rows))
        return false;
    for (unsigned int i = 0; i < s->count; ++i) {
        const struct obs_life_entry *e = &rows[i];
        if (!s->ids[i] || e->id != s->ids[i] || e->ap != f.ap || !e->client || !e->epoch)
            return false;
        for (unsigned int j = 0; j < i; ++j)
            if (rows[j].client == e->client || rows[j].id == e->id)
                return false;
    }
    if (p->serial == UINT64_MAX) {
        p->blocked = true;
        return false;
    }
    slot->fence = f;
    slot->capture_id = ++p->serial;
    slot->captured_ms = s->captured_ms;
    slot->completed_ms = now;
    slot->count = s->count;
    for (unsigned int i = 0; i < s->count; ++i)
        slot->rows[i] = (struct obs_completed_row){rows[i].client, rows[i].id, rows[i].epoch};
    slot->valid = true;
    return true;
}
bool obs_completed_read(const struct obs_completed_pool *p,
    struct obs_completed_fence f, uint64_t now, struct obs_completed_ap *out)
{
    if (!out)
        return false;
    memset(out, 0, sizeof(*out));
    if (p->blocked || !valid(f) || p->session != f.session || now < p->last_ms)
        return false;
    for (unsigned int i = 0; i < OBS_LIFE_AP_MAX; ++i) {
        const struct obs_completed_ap *s = &p->slots[i];
        if (s->valid && same(s->fence, f) && now >= s->completed_ms &&
            now - s->captured_ms < OBS_REQ_TTL_MS) {
            *out = *s;
            return true;
        }
    }
    return false;
}
