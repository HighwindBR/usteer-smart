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

#include <unistd.h>
#include <stdarg.h>
#include <syslog.h>

#include <libubox/blobmsg_json.h>

#include "usteer.h"
#include "event.h"
#include "node.h"
#ifdef USTEER_OBSERVER_LAB
#include "observer/daemon_lifetime.h"
#include "observer/session.h"
#endif

struct ubus_context *ubus_ctx;
struct usteer_config config = {};
struct blob_attr *host_info_blob;
uint64_t current_time;
static int dump_time;

LIST_HEAD(node_handlers);

const char * const event_types[__EVENT_TYPE_MAX] = {
	[EVENT_TYPE_PROBE] = "probe",
	[EVENT_TYPE_AUTH] = "auth",
	[EVENT_TYPE_ASSOC] = "assoc",
};

void log_msg(char *msg)
{
	if (config.syslog)
		syslog(LOG_INFO, "%s\n", msg);
	else
		fprintf(stderr, "%s\n", msg);
}

void debug_msg(int level, const char *func, int line, const char *format, ...)
{
	va_list ap;

	if (config.debug_level < level)
		return;

	if (!config.syslog)
		fprintf(stderr, "[%s:%d] ", func, line);

	va_start(ap, format);
	if (config.syslog)
		vsyslog(level >= MSG_DEBUG ? LOG_DEBUG : LOG_INFO, format, ap);
	else
		vfprintf(stderr, format, ap);
	va_end(ap);

}

void debug_msg_cont(int level, const char *format, ...)
{
	va_list ap;

	if (config.debug_level < level)
		return;

	va_start(ap, format);
	vfprintf(stderr, format, ap);
	va_end(ap);
}


/* DEBUG: Hex dump helper function for Kirkwood diagnostics */
void debug_hexdump(const char *prefix, const void *data, int len)
{
	const unsigned char *buf = (const unsigned char *)data;
	int i, j;
	char hex_str[64], ascii_str[32];
	
	MSG(NETWORK, "%s (len=%d):\n", prefix, len);
	
	for (i = 0; i < len; i += 16) {
		hex_str[0] = '\0';
		ascii_str[0] = '\0';
		
		for (j = 0; j < 16 && i + j < len; j++) {
			unsigned char c = buf[i + j];
			sprintf(hex_str + strlen(hex_str), "%02x ", c);
			sprintf(ascii_str + strlen(ascii_str), "%c", (c >= 32 && c < 127) ? c : '.');
		}
		
		MSG(NETWORK, "  %04x: %-48s | %s\n", i, hex_str, ascii_str);
	}
}

void usteer_init_defaults(void)
{
	/* Release owned lists before resetting configuration. */
	free(config.ssid_list);
	free(config.aggressiveness_mac_list);
	memset(&config, 0, sizeof(config));

	config.syslog = true;
	config.debug_level = MSG_FATAL;
	
	config.ipv6 = false;
	config.local_mode = 0;

	config.sta_block_timeout = 30 * 1000;
	config.local_sta_timeout = 120 * 1000;
	config.measurement_report_timeout = 120 * 1000;
	config.local_sta_update = 1 * 1000;
	config.max_retry_band = 5;
	config.max_neighbor_reports = 8;
	config.seen_policy_timeout = 30 * 1000;
	config.signal_diff_threshold = 8;
	config.band_steering_threshold = 5;
	config.load_balancing_threshold = 0;
	config.local_mode = 0;
	config.remote_update_interval = 1000;
	config.initial_connect_delay = 0;
	config.remote_node_timeout = 10;
	config.aggressiveness = 1;
	config.reassociation_delay = 30;

	config.steer_reject_timeout = 60 * 1000;

	config.band_steering_interval = 0; /* opt-in */
	config.band_steering_min_snr = -60;
	config.band_steering_signal_threshold = 5;

	config.link_measurement_interval = 30 * 1000;

	config.probe_steering = 0;

	config.roam_kick_delay = 10 * 1000;
	config.roam_process_timeout = 5 * 1000;
	config.roam_scan_tries = 3;
	config.roam_scan_timeout = 0;
	config.roam_scan_interval = 20 * 1000;
	config.roam_beacon_req_interval  = 2000;
	config.roam_scan_snr = 0;
	config.roam_trigger_interval = 30 * 1000;
	config.roam_trigger_snr = 0;

	config.min_snr_kick_delay = 5 * 1000;

	config.load_kick_enabled = false;
	config.load_kick_threshold = 75;
	config.load_kick_delay = 10 * 1000;
	config.load_kick_min_clients = 10;
	config.load_kick_reason_code = 5; /* WLAN_REASON_DISASSOC_AP_BUSY */
}

void usteer_update_time(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	current_time = (uint64_t) ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int usage(const char *prog)
{
	fprintf(stderr, "Usage: %s [options]\n"
		"Options:\n"
		" -c <json>:    Managed startup with validated configuration snapshot\n"
#ifdef USTEER_OBSERVER_LAB
		" --lab-socket <path> [--observer [--observer-scope <names>]] -c <json>: isolated laboratory only\n"
#endif
		" -C <json>:    Validate configuration and exit (no runtime actions)\n"
		" -v:           Increase debug level (repeat for more messages):\n"
		"               1: info messages\n"
		"               2: debug messages\n"
		"               3: verbose debug messages\n"
		"               4: include network messages\n"
		"               5: include extra testing messages\n"
		" -i <name>:    Connect to other instances on interface <name>\n"
		" -s:		Output log messages via syslog instead of stderr\n"
		" -D <n>:	Do not daemonize, wait for <n> seconds and print\n"
		"		remote hosts and nodes\n"
		"\n", prog);
	return 1;
}

static void
usteer_dump_timeout(struct uloop_timeout *t)
{
	struct usteer_remote_host *host;
	struct usteer_remote_node *rn;
	struct blob_buf b = {};
	char *str;
	void *c;

	blob_buf_init(&b, 0);

	c = blobmsg_open_table(&b, "hosts");
	avl_for_each_element(&remote_hosts, host, avl)
		usteer_dump_host(&b, host);
	blobmsg_close_table(&b, c);

	c = blobmsg_open_table(&b, "nodes");
	for_each_remote_node(rn)
		usteer_dump_node(&b, &rn->node);
	blobmsg_close_table(&b, c);

	str = blobmsg_format_json(b.head, true);
	blob_buf_free(&b);

	puts(str);
	free(str);

	uloop_end();
}

int main(int argc, char **argv)
{
	struct uloop_timeout dump_timer;
	struct blob_buf initial = {};
	bool managed = argc == 3 && !strcmp(argv[1], "-c");
	bool check = argc == 3 && !strcmp(argv[1], "-C");
	int ch;
#ifdef USTEER_OBSERVER_LAB
	const char *lab_socket = NULL;
	bool lab_observer = false;
	const char *lab_scope = NULL;
	uint64_t lab_session = 0;
	/* Explicit managed invocation only. No implicit socket or env switch. */
	if (argc > 1 && !strcmp(argv[1], "--lab-socket")) {
		if ((argc != 5 && argc != 6 && argc != 8) || argv[2][0] != '/')
			return usage(argv[0]);
		lab_socket = argv[2];
		lab_observer = (argc == 6 || argc == 8) && !strcmp(argv[3], "--observer");
		if ((argc != 5 && !lab_observer) || strcmp(argv[argc-2], "-c"))
			return usage(argv[0]);
		if (argc == 8 && strcmp(argv[4], "--observer-scope"))
			return usage(argv[0]);
		if (argc == 8)
			lab_scope = argv[5];
		if (lab_scope && !obs_daemon_scope_configure(lab_scope)) {
			fprintf(stderr, "observer-lab: invalid scope configuration\n");
			return 2;
		}
		managed = true;
		check = false;
	}
#endif

	usteer_init_defaults();

	/* Managed invocations use one complete JSON snapshot, never a
	 * mixture of legacy CLI flags and post-start configuration RPCs. */
	if (managed || check) {
		int ret;

		if (blob_buf_init(&initial, 0) ||
		    !blobmsg_add_json_from_string(&initial, argv[argc-1])) {
			fprintf(stderr, "usteer: invalid startup JSON\n");
			blob_buf_free(&initial);
			return 2;
		}
		ret = usteer_config_apply(initial.head, true, true);
		if (ret || check) {
			if (ret)
				fprintf(stderr, "usteer: startup configuration rejected (%d)\n", ret);
			blob_buf_free(&initial);
			return ret;
		}
	} else while ((ch = getopt(argc, argv, "D:i:sv")) != -1) {
		switch(ch) {
		case 'v':
			config.debug_level++;
			break;
		case 's':
			config.syslog = true;
			break;
		case 'i':
			usteer_interface_add(optarg);
			break;
		case 'D':
			dump_time = atoi(optarg);
			break;
		default:
			return usage(argv[0]);
		}
	}

#ifdef USTEER_OBSERVER_LAB
	/* No operational object or broker connection before entropy succeeds. */
	if (lab_observer && (!obs_session_generate(&lab_session) ||
	    !obs_daemon_start(lab_session))) {
		fprintf(stderr, "observer-lab: session unavailable\n");
		blob_buf_free(&initial);
		return 2;
	}
	if (lab_observer)
		obs_daemon_coverage_set(true);
#endif

	openlog("usteer", 0, LOG_USER);

	config_set_event_log_types(NULL);
	usteer_update_time();
	uloop_init();

#ifdef USTEER_OBSERVER_LAB
	ubus_ctx = ubus_connect(lab_socket);
#else
	ubus_ctx = ubus_connect(NULL);
#endif
	if (!ubus_ctx) {
#ifdef USTEER_OBSERVER_LAB
		if (lab_observer) {
			obs_daemon_coverage_set(false);
			obs_daemon_stop();
		}
#endif
		fprintf(stderr, "Failed to connect to ubus\n");
		blob_buf_free(&initial);
		uloop_done();
		return -1;
	}

#ifdef USTEER_OBSERVER_LAB
	if (lab_observer && !obs_daemon_transport_attach(ubus_ctx)) {
		/* Fail closed for Observer only; retain the legacy transport. */
		obs_daemon_coverage_set(false);
		obs_daemon_stop();
	}
#endif
	ubus_add_uloop(ubus_ctx);
	/* No operational ubus object or hostapd subscription exists until
	 * the validated startup snapshot is applied. */
	if (managed) {
		int ret = usteer_config_apply(initial.head, true, false);

		blob_buf_free(&initial);
		if (ret) {
#ifdef USTEER_OBSERVER_LAB
			if (lab_observer) {
				obs_daemon_coverage_set(false);
				obs_daemon_stop();
			}
#endif
			ubus_free(ubus_ctx);
			uloop_done();
			return ret;
		}
	}
	if (dump_time) {
		dump_timer.cb = usteer_dump_timeout;
		uloop_timeout_set(&dump_timer, dump_time * 1000);
	} else {
		usteer_ubus_init(ubus_ctx);
		usteer_local_nodes_init(ubus_ctx);
	}
#ifdef USTEER_OBSERVER_LAB
	if (lab_scope)
		fprintf(stderr, "observer-lab: expected scope %s (no continuity authority)\n",
			obs_daemon_scope_mapped() ? "mapped" : "unavailable");
	if (lab_observer) {
		struct obs_runtime_state owner_state;
		fprintf(stderr, "observer-lab: session %s\n",
			obs_daemon_ready() ? "started" : "blocked during startup");
		/* Lab stderr only; no identifiers, public RPC or authority. */
		fprintf(stderr, "observer-lab: coordinator %s\n",
			obs_daemon_owner_state(lab_session,&owner_state) &&
			owner_state.phase==OBS_RUNTIME_WAIT_AUTHORITY ?
			"unavailable (no independent authority)" : "blocked");
	}
#endif
	uloop_run();
#ifdef USTEER_OBSERVER_LAB
	if (lab_observer) {
		obs_daemon_coverage_set(false);
		obs_daemon_stop();
		struct obs_runtime_state owner_state;
		if (obs_daemon_owner_state(lab_session,&owner_state) &&
		    owner_state.phase==OBS_RUNTIME_TERMINAL)
			fprintf(stderr, "observer-lab: coordinator terminal\n");
		fprintf(stderr, "observer-lab: session stopped\n");
	}
	if (lab_socket) {
		ubus_free(ubus_ctx);
		ubus_ctx = NULL;
	}
#endif

	uloop_done();
	return 0;
}
