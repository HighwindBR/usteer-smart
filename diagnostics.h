/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_DIAGNOSTICS_H
#define USTEER_DIAGNOSTICS_H
#include <stdint.h>
struct sta_info;
struct blob_buf;
enum usteer_diag_reason {
	DIAG_NOT_EVALUATED, DIAG_ELIGIBLE, DIAG_NOT_CONNECTED, DIAG_NODE_DISABLED,
	DIAG_UNKNOWN_SIGNAL, DIAG_AGGRESSION_DISABLED, DIAG_PENDING_KICK,
	DIAG_VALIDITY, DIAG_RESPONSE_COOLDOWN, DIAG_KICK_COOLDOWN,
	DIAG_CONNECTION_AGE, DIAG_NO_5GHZ_EVIDENCE, DIAG_BELOW_THRESHOLD,
	DIAG_NO_BTM_SUPPORT, DIAG_NO_TARGET, DIAG_SIGNAL_ABOVE_TRIGGER,
	DIAG_RPC_OK, DIAG_RPC_FAILED, DIAG_REASON_MAX
};
enum usteer_diag_event {
	DIAG_BAND_REQUEST, DIAG_ROAM_REQUEST, DIAG_QUERY_REPLY, DIAG_RESPONSE,
	DIAG_NO_CANDIDATE, DIAG_EVENT_MAX
};
#define USTEER_DIAG_CAPACITY 128
#define USTEER_DIAG_VERSION "0.2.0-r16"
enum usteer_diag_reason usteer_policy_roam_reason(struct sta_info *si, uint64_t *remaining);
void usteer_diag_record(struct sta_info *si, enum usteer_diag_event event, int status);
void usteer_diag_dump(struct blob_buf *b);
#endif
