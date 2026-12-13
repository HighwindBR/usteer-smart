/* SPDX-License-Identifier: GPL-2.0-only */
#include "request.h"
#include <string.h>

typedef char obs_req_budget_check[sizeof(struct obs_req_pool) <= OBS_REQ_BUDGET ? 1 : -1];
static bool valid(struct obs_req_binding b)
{
    return b.session && b.ap && b.context && b.context != UINT64_MAX &&
        b.gap && b.peer;
}
static bool same(struct obs_req_binding a, struct obs_req_binding b)
{
    return a.session == b.session && a.ap == b.ap && a.context == b.context &&
        a.config == b.config && a.gap == b.gap && a.peer == b.peer && a.seq == b.seq;
}
static bool clock_ok(struct obs_req_pool *p, uint64_t now)
{
    if (!now || now < p->last_ms) {
        p->blocked = true;
        return false;
    }
    if (p->blocked)
        return false;
    p->last_ms = now;
    return true;
}
static struct obs_req_stage *find(struct obs_req_pool *p, uint64_t ap)
{
    if (ap)
        for (unsigned int i = 0; i < OBS_LIFE_AP_MAX; ++i)
            if (p->slots[i].ticket && p->slots[i].binding.ap == ap)
                return &p->slots[i];
    return NULL;
}
bool obs_req_cancel(struct obs_req_pool *p, uint64_t ap)
{
    struct obs_req_stage *s = find(p, ap);
    if (!s)
        return false;
    memset(s, 0, sizeof(*s));
    return true;
}
void obs_req_clear(struct obs_req_pool *p)
{
    memset(p->slots, 0, sizeof(p->slots));
}
void obs_req_stop(struct obs_req_pool *p)
{
    obs_req_clear(p);
    p->blocked = true;
}
bool obs_req_open(struct obs_req_pool *p, struct obs_req_binding b, uint64_t now)
{
    if (obs_req_cancel(p, b.ap))
        return false; /* unresolved prior request */
    if (!valid(b) || !clock_ok(p, now))
        return false;
    if (p->serial == UINT64_MAX) {
        p->blocked = true;
        return false;
    }
    for (unsigned int i = 0; i < OBS_LIFE_AP_MAX; ++i) {
        struct obs_req_stage *s = &p->slots[i];
        if (s->ticket)
            continue;
        *s = (struct obs_req_stage){ .binding = b, .ticket = ++p->serial, .issued_ms = now };
        return true;
    }
    return false;
}
uint64_t obs_req_data(struct obs_req_pool *p, struct obs_req_binding b, uint64_t now)
{
    struct obs_req_stage *s = find(p, b.ap);
    if (!s)
        return 0;
    if (!clock_ok(p, now) || !same(s->binding, b) || s->bad || s->seen ||
        now < s->issued_ms || now - s->issued_ms >= OBS_REQ_TTL_MS) {
        s->bad = true;
        return 0;
    }
    s->seen = true;
    s->captured_ms = now;
    return s->ticket;
}
bool obs_req_stage_rows(struct obs_req_pool *p, struct obs_req_binding b,
    uint64_t ticket, uint64_t revision, const uint64_t *ids, unsigned int count)
{
    struct obs_req_stage *s = find(p, b.ap);
    if (!s || s->ticket != ticket)
        return false; /* do not overwrite a replacement request */
    if (p->blocked || !same(s->binding, b) || s->bad || !s->seen || s->staged ||
        !revision || count > OBS_LIFE_ENTRY_MAX || (count && !ids)) {
        s->bad = true;
        return false;
    }
    for (unsigned int i = 0; i < count; ++i) {
        if (!ids[i]) {
            s->bad = true;
            return false;
        }
        for (unsigned int j = 0; j < i; ++j)
            if (ids[i] == ids[j]) {
                s->bad = true;
                return false;
            }
    }
    if (count)
        memcpy(s->ids, ids, count * sizeof(*ids));
    s->count = count;
    s->revision = revision;
    s->staged = true;
    return true;
}
bool obs_req_take(struct obs_req_pool *p, struct obs_req_binding b,
    uint64_t now, uint64_t revision, bool success, struct obs_req_stage *out)
{
    struct obs_req_stage *s = find(p, b.ap);
    memset(out, 0, sizeof(*out));
    if (!s)
        return false;
    bool ok = clock_ok(p, now) && success && same(s->binding, b) &&
        s->seen && s->staged && !s->bad && revision && s->revision == revision &&
        now >= s->captured_ms && now >= s->issued_ms &&
        now - s->issued_ms < OBS_REQ_TTL_MS;
    if (ok)
        *out = *s;
    memset(s, 0, sizeof(*s));
    return ok;
}
