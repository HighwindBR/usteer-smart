/* SPDX-License-Identifier: GPL-2.0-only */
#include "lifetime.h"
#include <stddef.h>
#include <string.h>

typedef char obs_life_budget_check[(sizeof(struct obs_lifetime) <= OBS_LIFE_BUDGET) ? 1 : -1];

static enum obs_life_status ready(const struct obs_lifetime *s)
{
    if (!s || !s->session)
        return OBS_LIFE_INVALID;
    return s->blocked ? OBS_LIFE_EXHAUSTED : OBS_LIFE_OK;
}
static uint64_t issue(struct obs_lifetime *s)
{
    if (s->high == UINT64_MAX) {
        s->blocked = true;
        return 0;
    }
    return ++s->high;
}
static bool contains(const uint64_t *ids, size_t n, uint64_t id)
{
    if (!id)
        return false;
    for (size_t i = 0; i < n; ++i)
        if (ids[i] == id)
            return true;
    return false;
}
static uint64_t *slots(struct obs_lifetime *s, enum obs_life_kind kind, size_t *n)
{
    if (kind == OBS_LIFE_AP) {
        *n = OBS_LIFE_AP_MAX;
        return s->aps;
    }
    if (kind == OBS_LIFE_CLIENT) {
        *n = OBS_LIFE_CLIENT_MAX;
        return s->clients;
    }
    return NULL;
}
enum obs_life_status obs_life_init(struct obs_lifetime *s, uint64_t session)
{
    if (!s || !session || s->session)
        return OBS_LIFE_INVALID;
    memset(s, 0, sizeof(*s));
    s->session = session;
    return OBS_LIFE_OK;
}
enum obs_life_status obs_life_create(struct obs_lifetime *s,
    enum obs_life_kind kind, uint64_t *id)
{
    enum obs_life_status st = ready(s);
    size_t n = 0;
    if (!id)
        return OBS_LIFE_INVALID;
    *id = 0;
    if (st != OBS_LIFE_OK)
        return st;
    uint64_t *p = slots(s, kind, &n);
    if (!p)
        return OBS_LIFE_INVALID;
    for (size_t i = 0; i < n; ++i) {
        if (p[i])
            continue;
        *id = issue(s);
        if (!*id)
            return OBS_LIFE_EXHAUSTED;
        p[i] = *id;
        return OBS_LIFE_CHANGED;
    }
    return OBS_LIFE_FULL;
}
enum obs_life_status obs_life_remove(struct obs_lifetime *s,
    enum obs_life_kind kind, uint64_t id)
{
    enum obs_life_status st = ready(s);
    size_t n = 0;
    if (st != OBS_LIFE_OK)
        return st;
    uint64_t *p = slots(s, kind, &n);
    if (!p || !id)
        return OBS_LIFE_INVALID;
    for (size_t i = 0; i < n; ++i) {
        if (p[i] != id)
            continue;
        for (size_t j = 0; j < OBS_LIFE_ENTRY_MAX; ++j)
            if (s->entries[j].id &&
                (kind == OBS_LIFE_AP ? s->entries[j].ap : s->entries[j].client) == id)
                return OBS_LIFE_BUSY;
        p[i] = 0;
        return OBS_LIFE_CHANGED;
    }
    return OBS_LIFE_NOT_FOUND;
}
enum obs_life_status obs_life_entry_create(struct obs_lifetime *s,
    uint64_t ap, uint64_t client, uint64_t *id)
{
    enum obs_life_status st = ready(s);
    struct obs_life_entry *free_slot = NULL;
    if (!id)
        return OBS_LIFE_INVALID;
    *id = 0;
    if (st != OBS_LIFE_OK)
        return st;
    if (!contains(s->aps, OBS_LIFE_AP_MAX, ap) ||
        !contains(s->clients, OBS_LIFE_CLIENT_MAX, client))
        return OBS_LIFE_NOT_FOUND;
    for (size_t i = 0; i < OBS_LIFE_ENTRY_MAX; ++i) {
        struct obs_life_entry *e = &s->entries[i];
        if (!e->id) {
            if (!free_slot)
                free_slot = e;
        } else if (e->ap == ap && e->client == client) {
            return OBS_LIFE_BUSY;
        }
    }
    if (!free_slot)
        return OBS_LIFE_FULL;
    *id = issue(s);
    if (!*id)
        return OBS_LIFE_EXHAUSTED;
    *free_slot = (struct obs_life_entry){ .id = *id, .ap = ap, .client = client };
    return OBS_LIFE_CHANGED;
}
enum obs_life_status obs_life_entry_remove(struct obs_lifetime *s, uint64_t id)
{
    enum obs_life_status st = ready(s);
    if (st != OBS_LIFE_OK)
        return st;
    if (!id)
        return OBS_LIFE_INVALID;
    for (size_t i = 0; i < OBS_LIFE_ENTRY_MAX; ++i) {
        if (s->entries[i].id != id)
            continue;
        memset(&s->entries[i], 0, sizeof(s->entries[i]));
        return OBS_LIFE_CHANGED;
    }
    return OBS_LIFE_NOT_FOUND;
}
enum obs_life_status obs_life_associated(struct obs_lifetime *s,
    uint64_t id, bool connected, uint64_t *epoch)
{
    enum obs_life_status st = ready(s);
    if (!epoch)
        return OBS_LIFE_INVALID;
    *epoch = 0;
    if (st != OBS_LIFE_OK)
        return st;
    if (!id)
        return OBS_LIFE_INVALID;
    for (size_t i = 0; i < OBS_LIFE_ENTRY_MAX; ++i) {
        struct obs_life_entry *e = &s->entries[i];
        if (e->id != id)
            continue;
        if (connected == (e->epoch != 0)) {
            *epoch = e->epoch;
            return OBS_LIFE_OK;
        }
        if (connected) {
            *epoch = issue(s);
            if (!*epoch)
                return OBS_LIFE_EXHAUSTED;
        }
        e->epoch = *epoch;
        return OBS_LIFE_CHANGED;
    }
    return OBS_LIFE_NOT_FOUND;
}
enum obs_life_status obs_life_read(const struct obs_lifetime *s,
    uint64_t session, uint64_t id, struct obs_life_entry *out)
{
    enum obs_life_status st = ready(s);
    if (!out)
        return OBS_LIFE_INVALID;
    memset(out, 0, sizeof(*out));
    if (st != OBS_LIFE_OK)
        return st;
    if (!id || session != s->session)
        return OBS_LIFE_INVALID;
    for (size_t i = 0; i < OBS_LIFE_ENTRY_MAX; ++i) {
        if (s->entries[i].id == id) {
            *out = s->entries[i];
            return OBS_LIFE_OK;
        }
    }
    return OBS_LIFE_NOT_FOUND;
}
