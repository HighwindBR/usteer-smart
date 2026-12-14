/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_OBSERVER_RUNTIME_OWNER_H
#define USTEER_OBSERVER_RUNTIME_OWNER_H
#include "lease_coordinator.h"

/* Serialized lab runtime only. Existence of a session is NOT authority.
 * No binding, grant, evaluation, publication, or RPC entry point exists.
 * The fixed coordinator slot remains uninitialized in the daemon.
 * An independently authorized future binding is a separate design gate.
 * A boundary serial is NOT a proof/evaluation generation or RF timestamp. */
enum obs_runtime_phase {
    OBS_RUNTIME_IDLE, OBS_RUNTIME_WAIT_AUTHORITY, OBS_RUNTIME_TERMINAL
};
enum obs_daemon_boundary_kind {
    OBS_DAEMON_BOUNDARY_PENDING, OBS_DAEMON_BOUNDARY_REVOKE,
    OBS_DAEMON_BOUNDARY_TERMINAL
};
struct obs_runtime_state {
    uint64_t session, serial, last_ms;
    enum obs_runtime_phase phase;
};
struct obs_runtime_owner {
    struct obs_runtime_state state;
    struct obs_lease_coordinator coordinator;
};
bool obs_runtime_owner_start(struct obs_runtime_owner *o,uint64_t session,uint64_t now);
bool obs_runtime_owner_boundary(struct obs_runtime_owner *o,uint64_t session,
    enum obs_daemon_boundary_kind kind,uint64_t ap,uint64_t now);
/* Private diagnostic only. Exact session; no capture, rows, or authority. */
bool obs_runtime_owner_state(const struct obs_runtime_owner *o,uint64_t session,
    struct obs_runtime_state *out);
#endif
