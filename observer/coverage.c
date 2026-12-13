/* SPDX-License-Identifier: GPL-2.0-only */
#include "coverage.h"
#include <string.h>

typedef char obs_coverage_budget[(sizeof(struct obs_coverage) <= 1024u) ? 1 : -1];
static void clear_rows(struct obs_coverage *c)
{
    memset(c->rows, 0, sizeof(c->rows));
    c->context = 0;
    c->active = false;
    c->tainted = false;
}
void obs_coverage_enable(struct obs_coverage *c, bool enabled)
{
    clear_rows(c);
    c->validated = c->processed = c->associated = 0;
    c->enabled = enabled;
    c->result = enabled ? OBS_COV_INCOMPLETE : OBS_COV_DISABLED;
}
void obs_coverage_reject(struct obs_coverage *c)
{
    if (!c->enabled)
        return;
    c->result = OBS_COV_INCOMPLETE;
    if (c->active)
        c->tainted = true;
}
uint64_t obs_coverage_begin(struct obs_coverage *c, uint64_t context)
{
    if (!c->enabled)
        return 0;
    obs_coverage_reject(c);
    if (c->active)
        return 0; /* nested writer poisons the outer attempt */
    clear_rows(c);
    c->validated = c->processed = c->associated = 0;
    if (c->blocked || c->serial == UINT64_MAX) {
        c->blocked = true;
        return 0;
    }
    if (!context || context == UINT64_MAX)
        return 0;
    c->context = context;
    c->active = true;
    return ++c->serial;
}
static bool current(const struct obs_coverage *c, uint64_t ticket)
{
    return c->enabled && c->active && ticket && ticket == c->serial;
}
void obs_coverage_row(struct obs_coverage *c, uint64_t ticket,
    const uint8_t key[6], bool associated)
{
    if (!current(c, ticket) || c->tainted)
        return;
    if (!key || c->validated == OBS_COVERAGE_MAX) {
        obs_coverage_reject(c);
        return;
    }
    for (unsigned int i = 0; i < c->validated; ++i)
        if (!memcmp(c->rows[i].key, key, 6)) {
            obs_coverage_reject(c);
            return;
        }
    struct obs_coverage_row *row = &c->rows[c->validated++];
    memcpy(row->key, key, 6);
    row->expected_assoc = associated;
}
void obs_coverage_processed(struct obs_coverage *c, uint64_t ticket,
    const uint8_t key[6], bool associated)
{
    if (!current(c, ticket) || c->tainted)
        return;
    if (key)
        for (unsigned int i = 0; i < c->validated; ++i) {
            struct obs_coverage_row *row = &c->rows[i];
            if (memcmp(row->key, key, 6))
                continue;
            if (!row->processed && row->expected_assoc == associated) {
                row->processed = true;
                c->processed++;
                if (associated)
                    c->associated++;
                return;
            }
            break;
        }
    obs_coverage_reject(c);
}
void obs_coverage_end(struct obs_coverage *c, uint64_t ticket,
    uint64_t context, bool settled, unsigned int associated)
{
    if (!current(c, ticket))
        return;
    c->result = settled && !c->tainted && context == c->context &&
        c->validated == c->processed && associated == c->associated ?
        OBS_COV_ROWS_OK : OBS_COV_INCOMPLETE;
    clear_rows(c);
}
