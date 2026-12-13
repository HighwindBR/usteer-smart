/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_OBSERVER_LIFETIME_H
#define USTEER_OBSERVER_LIFETIME_H
#include <stdbool.h>
#include <stdint.h>

#define OBS_LIFE_AP_MAX 16u
#define OBS_LIFE_CLIENT_MAX 64u
#define OBS_LIFE_ENTRY_MAX 64u
#define OBS_LIFE_BUDGET (8u * 1024u)

/* Producer-owned process-local identities. Call only at actual lifecycle
 * boundaries; never allocate at read, lookup, replay or batch assembly.
 * No addresses, pointers, RF identity, clock or legacy calls. A zero token
 * is unavailable. All issued identities (including epochs) share a single
 * monotonic, nonrecycling domain. Caller synchronously invalidates dependent
 * state on change or incomplete coverage. Not yet a live daemon adapter. */
struct obs_life_entry {
    uint64_t id, ap, client, epoch;
};
struct obs_lifetime {
    uint64_t session, high;
    uint64_t aps[OBS_LIFE_AP_MAX], clients[OBS_LIFE_CLIENT_MAX];
    struct obs_life_entry entries[OBS_LIFE_ENTRY_MAX];
    bool blocked;
};
enum obs_life_status {
    OBS_LIFE_OK, OBS_LIFE_CHANGED, OBS_LIFE_INVALID, OBS_LIFE_FULL,
    OBS_LIFE_NOT_FOUND, OBS_LIFE_BUSY, OBS_LIFE_EXHAUSTED
};
enum obs_life_kind { OBS_LIFE_AP, OBS_LIFE_CLIENT };
/* Zero-initialize once. A blocked domain cannot be reused in this session. */
enum obs_life_status obs_life_init(struct obs_lifetime *s, uint64_t session);
enum obs_life_status obs_life_create(struct obs_lifetime *s,
    enum obs_life_kind kind, uint64_t *id);
enum obs_life_status obs_life_remove(struct obs_lifetime *s,
    enum obs_life_kind kind, uint64_t id);
enum obs_life_status obs_life_entry_create(struct obs_lifetime *s,
    uint64_t ap, uint64_t client, uint64_t *id);
enum obs_life_status obs_life_entry_remove(struct obs_lifetime *s, uint64_t id);
/* Call at confirmed association/disconnect boundary, not temporary
 * reconciliation markers. Stable repeated connected state preserves epoch.
 * A missing/ambiguous boundary requires caller revocation, not inference. */
enum obs_life_status obs_life_associated(struct obs_lifetime *s,
    uint64_t id, bool connected, uint64_t *epoch);
enum obs_life_status obs_life_read(const struct obs_lifetime *s,
    uint64_t session, uint64_t id, struct obs_life_entry *out);
#endif
