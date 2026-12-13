/*
 *   This program is free software; you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation; either version 2 of the License.
 *
 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.
 *
 *   You should have received a copy of the GNU General Public License
 *   along with this program; if not, write to the Free Software
 *   Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA 02111-1307, USA.
 *
 *   Copyright (C) 2020 embedd.ch 
 *   Copyright (C) 2020 Felix Fietkau <nbd@nbd.name> 
 *   Copyright (C) 2020 John Crispin <john@phrozen.org> 
 */

#ifndef __APMGR_H
#define __APMGR_H

#include <libubox/avl.h>
#include <libubox/blobmsg.h>
#include <libubox/uloop.h>
#include <libubox/utils.h>
#include <libubox/kvlist.h>
#include <libubus.h>
#include "utils.h"
#include "timeout.h"
#include "diagnostics.h"
#include "telemetry.h"

#define NO_SIGNAL 0xff

#define __STR(x)		#x
#define _STR(x)			__STR(x)

#define APMGR_V6_MCAST_GROUP	"ff02::4150"

#define APMGR_PORT		16720 /* AP */
#define APMGR_PORT_STR		_STR(APMGR_PORT)
#define APMGR_BUFLEN		(64 * 1024)

#define DIV_ROUND_UP(n,d) ((n) / (d) + ((n) % (d) != 0))

enum usteer_event_type {
	EVENT_TYPE_PROBE,
	EVENT_TYPE_ASSOC,
	EVENT_TYPE_AUTH,
	__EVENT_TYPE_MAX,
};

enum usteer_node_type {
	NODE_TYPE_LOCAL,
	NODE_TYPE_REMOTE,
};

enum usteer_sta_connection_state {
	STA_NOT_CONNECTED = 0,
	STA_CONNECTED = 1,
	STA_DISCONNECTED = 2,
};

enum usteer_beacon_measurement_mode {
	BEACON_MEASUREMENT_PASSIVE = 0,
	BEACON_MEASUREMENT_ACTIVE = 1,
	BEACON_MEASUREMENT_TABLE = 2,
};

enum usteer_kick_reason_code
{
	KICK_REASON_UNSPECIFIED = 1,
	KICK_REASON_LOAD = 5,
	KICK_REASON_BSS_TRANSITION = 12,
};

struct sta_info;
struct usteer_local_node;
struct usteer_remote_host;

struct usteer_node {
#ifdef USTEER_OBSERVER_LAB
	uint64_t observer_id; /* local object lifetime, not RF identity */
#endif
	struct avl_node avl;
	struct list_head sta_info;
	struct list_head measurements;

	enum usteer_node_type type;

	struct blob_attr *rrm_nr;
	struct blob_attr *node_info;
	char ssid[33];
	uint8_t bssid[6];

	bool disabled;
	int freq;
	int channel;
	int op_class;
	int noise;
	int n_assoc;
	int max_assoc;
	int load;

	struct {
		int source;
		int target;
	} roam_events;

	uint64_t created;
	/* Process-local unique observed AP generation, never a hardware identity. */
	uint64_t telemetry_context;
};

struct usteer_scan_request {
	int n_freq;
	int *freq;

	bool passive;
};

struct usteer_scan_result {
	uint8_t bssid[6];
	char ssid[33];

	int freq;
	int signal;
};

struct usteer_survey_data {
	uint16_t freq;
	int8_t noise;

	uint64_t time;
	uint64_t time_busy;
};

struct usteer_freq_data {
	uint16_t freq;

	uint8_t txpower;
	bool dfs;
};

struct usteer_node_handler {
	struct list_head list;

	void (*init_node)(struct usteer_node *);
	void (*free_node)(struct usteer_node *);
	void (*update_node)(struct usteer_node *);
	void (*update_sta)(struct usteer_node *, struct sta_info *);
	void (*get_survey)(struct usteer_node *, void *,
			   void (*cb)(void *priv, struct usteer_survey_data *d));
	void (*get_freqlist)(struct usteer_node *, void *,
			     void (*cb)(void *priv, struct usteer_freq_data *f));
	int (*scan)(struct usteer_node *, struct usteer_scan_request *,
		    void *, void (*cb)(void *priv, struct usteer_scan_result *r));
};

struct usteer_config {
	bool syslog;
	uint32_t debug_level;

	bool ipv6;
	bool local_mode;

	uint32_t sta_block_timeout;
	uint32_t local_sta_timeout;
	uint32_t local_sta_update;

	uint32_t max_retry_band;
	uint32_t seen_policy_timeout;
	uint32_t measurement_report_timeout;

	bool assoc_steering;
	bool probe_steering;
	bool suppress_btm_query_replies; /* opt-in strict passive profile */

	uint32_t max_neighbor_reports;

	uint32_t band_steering_threshold;
	uint32_t load_balancing_threshold;

	uint32_t remote_update_interval;
	uint32_t remote_node_timeout;

	uint32_t aggressiveness;
	struct blob_attr *aggressiveness_mac_list;
	uint32_t aggressive_disassoc_timer;
	uint32_t reassociation_delay;

	int32_t min_snr;
	uint32_t min_snr_kick_delay;
	int32_t min_connect_snr;
	uint32_t signal_diff_threshold;

	uint32_t steer_reject_timeout;

	int32_t roam_scan_snr;
	uint32_t roam_process_timeout;

	uint32_t roam_scan_tries;
	uint32_t roam_scan_timeout;
	uint32_t roam_scan_interval;

	int32_t roam_trigger_snr;
	uint32_t roam_trigger_interval;

	uint32_t roam_kick_delay;

	uint32_t band_steering_interval;
	int32_t band_steering_min_snr;
	uint32_t band_steering_signal_threshold;

	uint32_t link_measurement_interval;
	bool target_measurement_enabled;
	uint32_t roam_beacon_req_interval; /* upstream paced RRM requests */

	uint32_t initial_connect_delay;

	bool load_kick_enabled;
	uint32_t load_kick_threshold;
	uint32_t load_kick_delay;
	uint32_t load_kick_min_clients;
	uint32_t load_kick_reason_code;

	const char *node_up_script;
	uint32_t event_log_mask;

	struct blob_attr *ssid_list;
};

struct usteer_bss_tm_query {
	struct list_head list;

	/* Can't use sta_info here, as the STA might already be deleted */
	uint8_t sta_addr[6];
	uint8_t dialog_token;
	uint64_t config_generation;
};

struct sta_info_stats {
	uint32_t requests;
	uint32_t blocked_cur;
	uint32_t blocked_total;
	uint32_t blocked_last_time;
};

enum roam_trigger_state {
	ROAM_TRIGGER_IDLE,
	ROAM_TRIGGER_SCAN,
	ROAM_TRIGGER_SCAN_DONE,
};

enum usteer_pending_kick_origin {
	USTEER_KICK_NONE,
	USTEER_KICK_BAND,
	USTEER_KICK_ROAM,
};

struct sta_info {
#ifdef USTEER_OBSERVER_LAB
	uint64_t observer_id; /* entry lifetime, separate from association epoch */
#endif
	struct list_head list;
	struct list_head node_list;

	struct usteer_node *node;
	struct sta *sta;

	struct usteer_timeout timeout;

	struct sta_info_stats stats[__EVENT_TYPE_MAX];
	uint64_t created;
	uint64_t seen;

	uint64_t connected_since;
	uint64_t last_connected;
	/* Advances on observed disconnect; not a proof of RF continuity. */
	uint64_t association_epoch;

	int signal;
	struct usteer_uplink_sample uplink;

	uint8_t rrm;
	bool bss_transition;
	bool mbo;

	enum roam_trigger_state roam_state;
	uint8_t roam_tries;
	uint64_t roam_event;
	uint64_t roam_transition_request_validity_end;
	uint64_t roam_transition_start;
	uint64_t roam_kick;
	uint64_t roam_scan_start;
	uint64_t roam_scan_timeout_start;

	struct {
		uint8_t status_code;
		uint64_t timestamp;
	} bss_transition_response;

	struct {
		bool below_snr;
		int signal_threshold;
	} band_steering;

	/* Last evaluated decisions; diagnostics never drive the policy. */
	enum usteer_diag_reason diag_band, diag_roam;
	uint64_t diag_band_time, diag_roam_time;
	uint64_t kick_time;
	enum usteer_pending_kick_origin kick_origin;

	int kick_count;

	uint32_t below_min_snr;

	uint8_t scan_band : 1;
	uint8_t connected : 2;
};

/* Pinned libubus queues object removal during sync RPC on registered socket.
 * Async client snapshots can still change this live entry before return.
 * This guard is not a lifetime reference and must not be used on freed memory. */
static inline bool usteer_assoc_unchanged(const struct sta_info *si,
	uint64_t epoch)
{
	return si->connected == STA_CONNECTED && si->association_epoch == epoch &&
		!si->node->disabled;
}

struct sta {
#ifdef USTEER_OBSERVER_LAB
	uint64_t observer_id;
#endif
	struct avl_node avl;
	struct list_head nodes;
	struct list_head measurements;
	struct list_head beacon_requests;

	uint8_t seen_2ghz : 1;
	uint8_t seen_5ghz : 1;
	uint8_t seen_6ghz : 1;

	uint32_t aggressiveness;

	uint8_t addr[6];
	uint64_t beacon_scan_time;
	bool have_beacon_scan_time;
	uint64_t beacon_request_time;
};

struct usteer_beacon_request {
	struct list_head list;
	uint32_t obj_id;
	uint64_t source_context;
	uint64_t association_epoch;
	uint64_t config_generation;
	char ssid[33];
	int channel;
	int op_class;
	enum usteer_beacon_measurement_mode mode;
};

struct usteer_measurement_report {
	struct usteer_timeout timeout;

	struct list_head list;

	struct usteer_node *node;
	struct list_head node_list;

	struct sta *sta;
	struct list_head sta_list;

	uint64_t timestamp;

	uint8_t rcpi;
	uint8_t rsni;
	/* Separate fixed slots; legacy fields above retain their original semantics. */
	struct usteer_telemetry_sample samples[MEAS_SOURCE_COUNT];
	struct usteer_beacon_signature previous_beacon[USTEER_BEACON_PREVIOUS_CAPACITY];
	uint32_t previous_beacon_next, displaced_repeat_count;
	uint64_t last_displaced_repeat_ms;
};

extern struct ubus_context *ubus_ctx;
extern struct usteer_config config;

/* A delayed local kick is authorized only by its originating policy. */
static inline void usteer_pending_kick_cancel(struct sta_info *si)
{
	si->kick_time = 0;
	si->kick_origin = USTEER_KICK_NONE;
}

static inline bool usteer_pending_kick_allowed(const struct sta_info *si)
{
	if (!si->kick_time || si->connected != STA_CONNECTED ||
	    si->sta->aggressiveness < 4)
		return false;
	switch (si->kick_origin) {
	case USTEER_KICK_BAND:
		return config.band_steering_interval != 0;
	case USTEER_KICK_ROAM:
		return config.roam_scan_snr || config.roam_trigger_snr;
	default:
		return false;
	}
}
extern struct list_head node_handlers;
extern struct avl_tree stations;
extern struct ubus_object usteer_obj;
extern uint64_t current_time;
extern const char * const event_types[__EVENT_TYPE_MAX];
extern struct blob_attr *host_info_blob;

void usteer_update_time(void);
void usteer_init_defaults(void);
int usteer_config_apply(struct blob_attr *msg, bool full, bool validate_only);
bool usteer_handle_sta_event(struct usteer_node *node, const uint8_t *addr,
			    enum usteer_event_type type, int freq, int signal);

int usteer_snr_to_signal(struct usteer_node *node, int snr);

void usteer_local_nodes_init(struct ubus_context *ctx);
void usteer_local_node_invalidate_btm_queries(void);
void usteer_local_node_kick(struct usteer_local_node *ln);

int usteer_local_node_get_beacon_interval(struct usteer_local_node *ln);

bool usteer_policy_node_below_max_assoc(struct usteer_node *node);
bool usteer_policy_can_perform_roam(struct sta_info *si);
void usteer_policy_trigger_client_scan(struct sta_info *si);
void usteer_policy_sta_cleanup(struct sta *sta);
void usteer_policy_cancel_beacon_requests(struct sta_info *si);
void usteer_policy_invalidate_beacon_requests(void);
extern uint64_t usteer_policy_config_generation;

void usteer_band_steering_perform_steer(struct usteer_local_node *ln);
void usteer_band_steering_sta_update(struct sta_info *si);
bool usteer_band_steering_is_target(struct usteer_local_node *ln, struct usteer_node *node);

void usteer_ubus_init(struct ubus_context *ctx);
void usteer_ubus_kick_client(struct sta_info *si, uint32_t kick_reason_code);
int usteer_ubus_beacon_request(struct sta *sta,
			       struct usteer_beacon_request *request);
int usteer_ubus_target_measurement(struct sta_info *si, struct usteer_node *target, uint64_t *id);
int usteer_ubus_band_steering_request(struct sta_info *si,
                                      uint8_t dialog_token,
                                      bool disassoc_imminent,
                                      uint32_t disassoc_timer,
                                      bool abridged,
                                      uint8_t validity_period);
int usteer_ubus_bss_transition_request(struct sta_info *si,
                                       uint8_t dialog_token,
                                       bool disassoc_imminent,
                                       uint32_t disassoc_timer,
                                       bool abridged,
                                       uint8_t validity_period,
                                       struct usteer_node *target_node);

struct sta *usteer_sta_get(const uint8_t *addr, bool create);
struct sta_info *usteer_sta_info_get(struct sta *sta, struct usteer_node *node, bool *create);

void usteer_sta_load_each_aggressiveness();

bool usteer_sta_supports_beacon_measurement_mode(struct sta_info *si, enum usteer_beacon_measurement_mode mode);
bool usteer_sta_supports_link_measurement(struct sta_info *si);

void usteer_sta_disconnected(struct sta_info *si);
void usteer_sta_info_update_timeout(struct sta_info *si, int timeout);
void usteer_sta_info_update(struct sta_info *si, int signal, bool avg);

static inline const char *usteer_node_name(struct usteer_node *node)
{
	return node->avl.key;
}
bool usteer_node_set_blob(struct blob_attr **dest, struct blob_attr *val);
bool usteer_node_update_data(struct blob_attr **dest, struct kvlist *kv,
	struct blob_attr *data, bool delete);

struct usteer_local_node *usteer_local_node_by_bssid(uint8_t *bssid);
struct usteer_remote_node *usteer_remote_node_by_bssid(uint8_t *bssid);
struct usteer_node *usteer_node_by_bssid(uint8_t *bssid);

struct usteer_node *usteer_node_get_next_neighbor(struct usteer_node *current_node, struct usteer_node *last);
bool usteer_check_request(struct sta_info *si, enum usteer_event_type type);

struct usteer_interface_stage;
int config_prepare_interfaces(struct blob_attr *data,
			      struct usteer_interface_stage **out);
void config_commit_interfaces(struct usteer_interface_stage *stage);
void config_discard_interfaces(struct usteer_interface_stage *stage);
void config_set_interfaces(struct blob_attr *data);
void config_get_interfaces(struct blob_buf *buf);

void config_commit_node_up_script(char *script);
void config_set_node_up_script(struct blob_attr *data);
void config_get_node_up_script(struct blob_buf *buf);

void config_commit_ssid_list(struct blob_attr *value);
void config_set_ssid_list(struct blob_attr *data);
void config_get_ssid_list(struct blob_buf *buf);

void config_commit_aggressiveness_mac_list(struct blob_attr *value);
void config_set_aggressiveness_mac_list(struct blob_attr *data);
void config_get_aggressiveness_mac_list(struct blob_buf *buf);

int usteer_interface_init(void);
void usteer_interface_add(const char *name);
void usteer_sta_node_cleanup(struct usteer_node *node);
void usteer_send_sta_update(struct sta_info *si);

int usteer_lua_init(void);
int usteer_lua_ubus_init(void);
void usteer_run_hook(const char *name, const char *arg);

void usteer_dump_node(struct blob_buf *buf, struct usteer_node *node);
void usteer_dump_host(struct blob_buf *buf, struct usteer_remote_host *host);

int usteer_measurement_get_rssi(struct usteer_measurement_report *report);

struct usteer_measurement_report * usteer_measurement_report_get(struct sta *sta, struct usteer_node *node, bool create);
void usteer_measurement_report_node_cleanup(struct usteer_node *node);
void usteer_measurement_report_sta_cleanup(struct sta *sta);
void usteer_measurement_report_del(struct usteer_measurement_report *mr);

struct usteer_measurement_report *
usteer_measurement_report_add(struct sta *sta, struct usteer_node *node, uint8_t rcpi, uint8_t rsni, uint64_t timestamp);
struct usteer_measurement_report *usteer_telemetry_add(struct sta *sta, struct usteer_node *target,
		struct usteer_node *receiver, enum usteer_measurement_source source,
		uint16_t rcpi, uint16_t rsni, uint64_t timestamp, const struct usteer_report_metadata *metadata);
void usteer_telemetry_parse_metadata(enum usteer_measurement_source source,
		struct blob_attr *msg, struct usteer_report_metadata *metadata);
/* A response owns a single bounded buffer. Zero-init before first use,
 * free buf on every outcome. Budget exhaustion is not an allocation error. */
struct usteer_telemetry_response {
	struct blob_buf buf;
	bool budget_exceeded;
};
bool usteer_telemetry_build_response(struct usteer_telemetry_response *response,
	uint64_t now, const struct usteer_telemetry_query *query);
bool usteer_telemetry_buffer_init(struct blob_buf *b);
bool usteer_telemetry_dump(struct blob_buf *b, uint64_t now);
bool usteer_telemetry_dump_query(struct blob_buf *b, uint64_t now,
	const struct usteer_telemetry_query *query);
void usteer_telemetry_invalidate(struct sta *sta, const uint8_t receiver[6]);
void usteer_telemetry_context_changed(struct usteer_node *node);


int usteer_ubus_trigger_link_measurement(struct sta_info *si);
#endif
