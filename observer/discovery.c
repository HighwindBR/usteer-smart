/* SPDX-License-Identifier: GPL-2.0-only */
#include "discovery.h"
#include <string.h>

typedef char discovery_budget_check[sizeof(struct obs_discovery) <= 512 ? 1 : -1];

void obs_discovery_invalidate(struct obs_discovery *d)
{
    d->valid = false;
    d->bad = true;
}
bool obs_discovery_begin(struct obs_discovery *d, uint64_t session,
    uint64_t config, uint64_t now, bool subscribed)
{
    /* The legacy source only enumerates at initialization. Do not permit
     * a caller to invent a second capture or switch process incarnation. */
    if (d->session || d->active || d->blocked) {
        obs_discovery_invalidate(d);
        d->blocked = true;
        return false;
    }
    if (!session || !now || !subscribed) {
        d->blocked = true;
        return false;
    }
    d->session = session;
    d->config = config;
    d->captured_ms = now;
    d->active = true;
    return true;
}
bool obs_discovery_note(struct obs_discovery *d, uint32_t peer)
{
    if (!d->active || d->bad || !peer || d->count == OBS_LIFE_AP_MAX)
        goto invalid;
    for (unsigned int i = 0; i < d->count; ++i)
        if (d->members[i].peer == peer)
            goto invalid;
    d->members[d->count++].peer = peer;
    return true;
invalid:
    obs_discovery_invalidate(d);
    return false;
}
bool obs_discovery_bind(struct obs_discovery *d, uint32_t peer, uint64_t ap)
{
    struct obs_discovery_member *m = NULL;
    if (!d->active || d->bad || !peer || !ap)
        goto invalid;
    for (unsigned int i = 0; i < d->count; ++i) {
        if (d->members[i].ap == ap)
            goto invalid;
        if (d->members[i].peer == peer)
            m = &d->members[i];
    }
    if (!m || m->ap)
        goto invalid;
    m->ap = ap;
    return true;
invalid:
    obs_discovery_invalidate(d);
    return false;
}
bool obs_discovery_finish(struct obs_discovery *d, uint64_t session,
    uint64_t config, uint64_t now, bool success, unsigned int matched)
{
    bool ok = d->active && !d->bad && !d->blocked && success &&
        d->session == session && d->config == config &&
        now >= d->captured_ms && now - d->captured_ms < OBS_DISCOVERY_TTL_MS &&
        matched == d->count;
    d->active = false;
    for (unsigned int i = 0; i < d->count; ++i)
        if (!d->members[i].ap)
            ok = false;
    if (!ok) {
        obs_discovery_invalidate(d);
        return false;
    }
    d->completed_ms = now;
    d->serial = 1; /* one non-reissued discovery token per session */
    d->valid = true;
    return true;
}
bool obs_discovery_read(const struct obs_discovery *d, uint64_t session,
    uint64_t config, uint64_t now, struct obs_discovery *out)
{
    if (!out || out == d)
        return false;
    memset(out, 0, sizeof(*out));
    if (!d->valid || d->active || d->bad || d->blocked ||
        !session || d->session != session || d->config != config ||
        now < d->completed_ms || now - d->captured_ms >= OBS_DISCOVERY_TTL_MS)
        return false;
    *out = *d;
    return true;
}
