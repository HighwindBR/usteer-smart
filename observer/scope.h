/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_OBSERVER_SCOPE_H
#define USTEER_OBSERVER_SCOPE_H
#include "discovery.h"
#define OBS_SCOPE_NAME_MAX 63u
#define OBS_SCOPE_TEXT_MAX (OBS_LIFE_AP_MAX*(OBS_SCOPE_NAME_MAX+1u)-1u)
/* Owned, one-shot lab CLI configuration. This is an expected set, NOT
 * authenticated event continuity or a production authorization. */
struct obs_scope_config {
    char names[OBS_LIFE_AP_MAX][OBS_SCOPE_NAME_MAX+1];
    unsigned int count;
    bool configured, blocked;
};
struct obs_scope_seen {
    const char *name; /* transient caller-owned name, never retained */
    uint64_t ap;
    uint32_t peer;
    bool enabled, subscribed;
};
struct obs_scope_mapping {
    struct obs_discovery_member members[OBS_LIFE_AP_MAX];
    uint64_t session, config, gap, discovery_id, discovery_ms;
    unsigned int count;
    bool bound, blocked;
};
bool obs_scope_parse(struct obs_scope_config *s,const char *text);
bool obs_scope_bind(struct obs_scope_mapping *m,const struct obs_scope_config *s,
    const struct obs_discovery *d,const struct obs_scope_seen *seen,unsigned int count,
    uint64_t session,uint64_t config,uint64_t gap,uint64_t now);
void obs_scope_revoke(struct obs_scope_mapping *m);
bool obs_scope_current(const struct obs_scope_mapping *m,const struct obs_discovery *d,
    uint64_t session,uint64_t config,uint64_t gap,uint64_t now);
#endif
