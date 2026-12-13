/* SPDX-License-Identifier: GPL-2.0-only */
#include "../observer/lifetime.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint64_t make(struct obs_lifetime *s, enum obs_life_kind kind)
{
    uint64_t id = 0;
    assert(obs_life_create(s, kind, &id) == OBS_LIFE_CHANGED && id);
    return id;
}
static uint64_t entry(struct obs_lifetime *s, uint64_t ap, uint64_t client)
{
    uint64_t id = 0;
    assert(obs_life_entry_create(s, ap, client, &id) == OBS_LIFE_CHANGED && id);
    return id;
}
static void lifecycle(void)
{
    struct obs_lifetime s = {0};
    struct obs_life_entry e;
    uint64_t epoch, old, again, ap2;
    assert(obs_life_init(&s, 17) == OBS_LIFE_OK);
    assert(obs_life_init(&s, 18) == OBS_LIFE_INVALID);
    uint64_t ap = make(&s, OBS_LIFE_AP), c = make(&s, OBS_LIFE_CLIENT);
    uint64_t id = entry(&s, ap, c);
    assert(obs_life_read(&s, 17, id, &e) == OBS_LIFE_OK && !e.epoch);
    assert(obs_life_associated(&s, id, true, &epoch) == OBS_LIFE_CHANGED && epoch > id);
    old = epoch;
    assert(obs_life_associated(&s, id, true, &again) == OBS_LIFE_OK && again == old);
    assert(obs_life_associated(&s, id, false, &epoch) == OBS_LIFE_CHANGED && !epoch);
    assert(obs_life_associated(&s, id, false, &epoch) == OBS_LIFE_OK && !epoch);
    assert(obs_life_associated(&s, id, true, &epoch) == OBS_LIFE_CHANGED && epoch > old);
    assert(obs_life_remove(&s, OBS_LIFE_AP, ap) == OBS_LIFE_BUSY);
    assert(obs_life_remove(&s, OBS_LIFE_CLIENT, c) == OBS_LIFE_BUSY);
    assert(obs_life_entry_remove(&s, id) == OBS_LIFE_CHANGED);
    assert(obs_life_remove(&s, OBS_LIFE_AP, ap) == OBS_LIFE_CHANGED);
    ap2 = make(&s, OBS_LIFE_AP);
    assert(ap2 > epoch);
    again = entry(&s, ap2, c);
    assert(again > ap2);
    assert(obs_life_read(&s, 17, id, &e) == OBS_LIFE_NOT_FOUND && !e.id);
    assert(obs_life_entry_remove(&s, id) == OBS_LIFE_NOT_FOUND);
    assert(obs_life_read(&s, 17, again, &e) == OBS_LIFE_OK && e.ap == ap2 && e.client == c);
    assert(obs_life_read(&s, 18, again, &e) == OBS_LIFE_INVALID && !e.id);
    assert(obs_life_entry_remove(&s, again) == OBS_LIFE_CHANGED);
    assert(obs_life_remove(&s, OBS_LIFE_CLIENT, c) == OBS_LIFE_CHANGED);
    assert(make(&s, OBS_LIFE_CLIENT) > again);
    puts("PASS lifetime distinct AP/client/entry and confirmed association transitions");
}
static void coverage(void)
{
    struct obs_lifetime s = {0};
    uint64_t aps[OBS_LIFE_AP_MAX], cs[OBS_LIFE_CLIENT_MAX], es[OBS_LIFE_ENTRY_MAX], id;
    assert(obs_life_init(&s, 1) == OBS_LIFE_OK);
    for (unsigned int i = 0; i < OBS_LIFE_AP_MAX; ++i)
        aps[i] = make(&s, OBS_LIFE_AP);
    assert(obs_life_create(&s, OBS_LIFE_AP, &id) == OBS_LIFE_FULL && !id);
    for (unsigned int i = 0; i < OBS_LIFE_CLIENT_MAX; ++i)
        cs[i] = make(&s, OBS_LIFE_CLIENT);
    assert(obs_life_create(&s, OBS_LIFE_CLIENT, &id) == OBS_LIFE_FULL && !id);
    assert(obs_life_entry_create(&s, cs[0], aps[0], &id) == OBS_LIFE_NOT_FOUND && !id);
    for (unsigned int i = 0; i < OBS_LIFE_ENTRY_MAX; ++i)
        es[i] = entry(&s, aps[0], cs[i]);
    assert(obs_life_entry_create(&s, aps[0], cs[0], &id) == OBS_LIFE_BUSY && !id);
    assert(obs_life_entry_create(&s, aps[1], cs[0], &id) == OBS_LIFE_FULL && !id);
    assert(obs_life_entry_remove(&s, es[0]) == OBS_LIFE_CHANGED);
    assert(entry(&s, aps[1], cs[0]) > es[OBS_LIFE_ENTRY_MAX - 1]);
    assert(obs_life_remove(&s, OBS_LIFE_AP, aps[1]) == OBS_LIFE_BUSY);
    puts("PASS lifetime bounded coverage duplicate refusal and stale slot reuse");
}
static void exhaustion(void)
{
    struct obs_lifetime s = {0};
    struct obs_life_entry e;
    uint64_t id, epoch;
    assert(obs_life_init(&s, 1) == OBS_LIFE_OK);
    uint64_t ap = make(&s, OBS_LIFE_AP), c = make(&s, OBS_LIFE_CLIENT);
    id = entry(&s, ap, c);
    s.high = UINT64_MAX - 1;
    assert(obs_life_associated(&s, id, true, &epoch) == OBS_LIFE_CHANGED && epoch == UINT64_MAX);
    assert(obs_life_create(&s, OBS_LIFE_AP, &epoch) == OBS_LIFE_EXHAUSTED && !epoch);
    assert(obs_life_read(&s, 1, id, &e) == OBS_LIFE_EXHAUSTED && !e.id);
    assert(obs_life_associated(&s, id, false, &epoch) == OBS_LIFE_EXHAUSTED && !epoch);
    assert(obs_life_init(&s, 2) == OBS_LIFE_INVALID);
    puts("PASS lifetime exhaustion fail closed without wrap or session reuse");
}
int main(void)
{
    lifecycle();
    coverage();
    exhaustion();
    printf("PASS lifetime native bytes=%zu\n", sizeof(struct obs_lifetime));
    return 0;
}
