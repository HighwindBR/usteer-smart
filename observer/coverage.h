/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_OBSERVER_COVERAGE_H
#define USTEER_OBSERVER_COVERAGE_H
#include <stdbool.h>
#include <stdint.h>

#define OBS_COVERAGE_MAX 64u
/* Lab-only row accounting for one existing local reconciliation callback.
 * No identity or time attestation, no global census, no Registry publication.
 * Private six-byte input keys exist only during the callback and are erased
 * at finish/disable; never exported. Ticket is an attempt fence, NOT a
 * topology, AP capture or RF identifier. Zero initialized = disabled. */
enum obs_coverage_result { OBS_COV_DISABLED, OBS_COV_INCOMPLETE, OBS_COV_ROWS_OK };
struct obs_coverage_row {
    uint8_t key[6];
    bool expected_assoc, processed;
};
struct obs_coverage {
    struct obs_coverage_row rows[OBS_COVERAGE_MAX];
    uint64_t serial, context;
    unsigned int validated, processed, associated;
    enum obs_coverage_result result;
    bool enabled, active, tainted, blocked;
};
void obs_coverage_enable(struct obs_coverage *c, bool enabled);
uint64_t obs_coverage_begin(struct obs_coverage *c, uint64_t context);
void obs_coverage_reject(struct obs_coverage *c);
void obs_coverage_row(struct obs_coverage *c, uint64_t ticket,
    const uint8_t key[6], bool associated);
void obs_coverage_processed(struct obs_coverage *c, uint64_t ticket,
    const uint8_t key[6], bool associated);
void obs_coverage_end(struct obs_coverage *c, uint64_t ticket,
    uint64_t context, bool settled, unsigned int associated);
#endif
