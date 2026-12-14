/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_OBSERVER_LEASE_GATE_H
#define USTEER_OBSERVER_LEASE_GATE_H
#include "continuity.h"

/* Separate, offline-only proof consumer. No daemon authority, no raw
 * census/proof commit API, no change to strict Registry. Caller owns
 * immutable current sources during each call; pointers are never retained.
 * A single writer MUST tick at every observed pending/loss boundary and
 * discard publications synchronously on every proof generation change,
 * and reset history/decisions on evaluation generation change or stop.
 * Default commit remains conservative: every new proof resets evaluation.
 * The explicitly synthetic uninterrupted commit is an experimental positive
 * control, not permission to suppress pending/loss notifications. */
struct obs_lease_sources {
    const struct obs_continuity *state;
    const struct obs_discovery *discovery;
    const struct obs_completed_pool *pool;
    const struct obs_closed_scope *scope;
};
struct obs_lease_gate {
    struct obs_continuity_authority authority;
    struct obs_leased_census active;
    /* Preserve proof watermarks across invalidation, never old rows. */
    struct obs_continuity_record high;
    uint64_t discovery_id,discovery_ms,discovery_completed_ms;
    uint64_t generation,last_now,floor_ms;
    uint64_t evaluation_generation,evaluation_floor_ms;
    enum obs_reg_status terminal;
    bool ready,stopped;
};
/* Bind once while the original discovery is still fresh. */
enum obs_reg_status obs_lease_gate_init(struct obs_lease_gate *g,
    const struct obs_continuity *state,const struct obs_discovery *d,uint64_t now);
enum obs_reg_status obs_lease_gate_commit(struct obs_lease_gate *g,
    uint64_t session,uint64_t generation,uint64_t now,const struct obs_lease_sources *src);
/* Synthetic model only: caller independently attests an uninterrupted
 * transition, with NO observed pending/unavailable interval. Ordinary
 * daemon captures cannot establish this. Even then retain evaluation
 * only for an adjacent lease, before old expiry, exact stable context and
 * revision. New proof ALWAYS fences old publications and writers. */
#ifndef USTEER_OBSERVER_RUNTIME_ONLY
enum obs_reg_status obs_lease_gate_commit_synthetic_uninterrupted(struct obs_lease_gate *g,
    uint64_t session,uint64_t generation,uint64_t now,const struct obs_lease_sources *src);
#endif
enum obs_reg_status obs_lease_gate_tick(struct obs_lease_gate *g,
    uint64_t session,uint64_t generation,uint64_t now,const struct obs_lease_sources *src);
enum obs_reg_status obs_lease_gate_invalidate(struct obs_lease_gate *g,
    uint64_t session,uint64_t generation,uint64_t now);
enum obs_reg_status obs_lease_gate_stop(struct obs_lease_gate *g,
    uint64_t session,uint64_t generation,uint64_t now);
/* Read reassembles against CURRENT sources and must match the committed
 * lease exactly; returns original stored provenance, not a renewed census.
 * Outputs must not overlap any input. */
enum obs_reg_status obs_lease_gate_read(const struct obs_lease_gate *g,
    uint64_t session,uint64_t generation,uint64_t now,const struct obs_lease_sources *src,
    struct obs_leased_census *out,uint64_t *validity_ms);
/* Context lookup for the synthetic evaluator only. No context is
 * returned without revalidating the exact currently committed proof. */
enum obs_reg_status obs_lease_gate_lookup(const struct obs_lease_gate *g,
    uint64_t session,uint64_t generation,uint64_t client,uint64_t now,
    const struct obs_lease_sources *src,struct obs_registered_context *out);
/* Both generations must be supplied by the trusted evaluation writer.
 * Does not rewrite capture time or RF identity. */
enum obs_reg_status obs_lease_gate_evaluation_lookup(const struct obs_lease_gate *g,
    uint64_t session,uint64_t proof_generation,uint64_t evaluation_generation,
    uint64_t client,uint64_t now,const struct obs_lease_sources *src,
    struct obs_registered_context *out);
#endif
