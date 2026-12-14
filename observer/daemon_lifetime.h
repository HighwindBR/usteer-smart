/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_OBSERVER_DAEMON_LIFETIME_H
#define USTEER_OBSERVER_DAEMON_LIFETIME_H
#include "lifetime.h"
#include "runtime_owner.h"

/* Lab-only hooks. No exported RPC. A trusted laboratory process or fixture
 * starts once before objects exist. Never retain legacy pointers: callers
 * store opaque tokens in lab-only object fields. A revision is a fence,
 * not a capture timestamp, registry generation or RF observation. */
bool obs_daemon_start(uint64_t session);
bool obs_daemon_ready(void);
uint64_t obs_daemon_session(void);
/* Internal local callback switch; no UCI or RPC activation. */
void obs_daemon_coverage_set(bool enabled);
/* Lab-only expected membership mapping; never grants continuity authority. */
bool obs_daemon_scope_configure(const char *text);
bool obs_daemon_scope_mapped(void);
/* No accepted signal/report provenance while reconciliation is in flight. */
bool obs_daemon_collection_ready(uint64_t ap);
/* Synchronous local revocation after a known boundary; never grants trust. */
void obs_daemon_scope_boundary(void);
/* Lab-only boundary observations. No continuity grant or new RPC.
 * PENDING is emitted immediately after dropping the prior completed AP
 * capture, before invoking the existing get_clients request. Unlike a
 * global gap it must not alter existing epoch/revision or legacy outcome.
 * The lab runtime owns a dormant coordinator; no authority is granted. */
bool obs_daemon_owner_state(uint64_t session,struct obs_runtime_state *out);
void obs_daemon_capture_pending(uint64_t ap);
/* Known discovery/scope loss without association or revision mutation. */
void obs_daemon_discovery_lost(void);
/* Accepted configuration generation boundary, not validate-only. */
void obs_daemon_config_changed(void);
struct ubus_context;
/* Chain the existing connection-lost callback, never reconnect or add RPCs. */
bool obs_daemon_transport_attach(struct ubus_context *ctx);
void obs_daemon_stop(void);
void obs_daemon_fault(void);
void obs_daemon_gap(void);
uint64_t obs_daemon_revision(void);
/* Changes on continuity loss, not expected in-census STA allocations. */
uint64_t obs_daemon_gap_token(void);
void obs_daemon_create(enum obs_life_kind kind, uint64_t *id);
void obs_daemon_remove(enum obs_life_kind kind, uint64_t *id);
void obs_daemon_entry_create(uint64_t ap, uint64_t client, uint64_t *id);
void obs_daemon_entry_remove(uint64_t *id);
void obs_daemon_disconnect(uint64_t id);
bool obs_daemon_settled(uint64_t ap, const uint64_t *ids, unsigned int count);
bool obs_daemon_read(uint64_t session, uint64_t id, struct obs_life_entry *out);
/* Private accepted uplink collection provenance, not RF or scope authority.
 * Keep the legacy collection timestamp and actual acceptance receipt distinct.
 * Observer epoch and legacy association_epoch are separate identity domains.
 * No station address, pointer, RF timestamp or RF identity is retained. */
#define OBS_UPLINK_CAPTURE_TTL_MS UINT64_C(5000)
struct obs_uplink_capture {
    uint64_t session, gap, revision, config, capture_id;
    uint64_t entry, client, ap, epoch, legacy_epoch, context;
    uint64_t collected_ms, receipt_ms;
    int frequency, signal, source;
};
struct sta_info;
/* For AP events pass the actual reported frequency; for the existing
 * station-average call it is only the local collection context, not RF. */
void obs_daemon_uplink_capture(const struct sta_info *si, int source_freq);
bool obs_daemon_uplink_read(const struct sta_info *si, uint64_t now,
    struct obs_uplink_capture *out);

/* Downlink provenance is private and bounded by a separate fixed ledger.
 * A successful read is provenance only; quality_flags can be nonzero.
 * No local-scope/continuity grant, RF timestamp or RF identity. */
#define OBS_DOWNLINK_CAPTURE_MAX 64u
#define OBS_DOWNLINK_CAPTURE_TTL_MS UINT64_C(5000)
struct obs_downlink_capture {
    uint64_t session, gap, revision, config, capture_id;
    uint64_t entry, client, receiver, target, epoch, legacy_epoch;
    uint64_t receiver_context, target_context, received_ms, receipt_ms;
    int receiver_freq, target_freq;
    unsigned int source;
    uint32_t quality_flags;
    uint8_t rcpi, rsni;
};
struct usteer_measurement_report;
void obs_daemon_downlink_capture(const struct usteer_measurement_report *mr,
    const struct sta_info *si, unsigned int source);
void obs_daemon_downlink_forget(const struct usteer_measurement_report *mr);
/* Internal to measurement's unique receiver/quality resolver. */
bool obs_daemon_downlink_bound(const struct usteer_measurement_report *mr,
    const struct sta_info *si, unsigned int source, uint64_t now,
    struct obs_downlink_capture *out);
bool obs_daemon_downlink_read(struct usteer_measurement_report *mr,
    unsigned int source, uint64_t now, struct obs_downlink_capture *out);

/* Internal, unscoped adapter outputs. True is binding availability only.
 * No scope grant; never use as an operational publication or action input. */
struct obs_r24_observation;
bool obs_daemon_uplink_observation(const struct sta_info *si,uint64_t now,
    struct obs_r24_observation *out);
bool obs_daemon_downlink_observation(struct usteer_measurement_report *mr,
    unsigned int source,uint64_t now,struct obs_r24_observation *out);
#endif
