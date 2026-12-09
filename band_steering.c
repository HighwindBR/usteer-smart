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
 *   Copyright (C) 2022 David Bauer <mail@david-bauer.net>
 */

#include "usteer.h"
#include "node.h"
#include "steering_safety.h"

void usteer_band_steering_sta_update(struct sta_info *si)
{
	if (si->connected == STA_NOT_CONNECTED) {
		if (si->band_steering.signal_threshold != NO_SIGNAL) {
			si->band_steering.signal_threshold = NO_SIGNAL;
		}
		return;
	}
	if (si->signal == NO_SIGNAL || si->node->freq <= 0 || si->node->freq >= 4000)
		return;
	if (!si->sta->seen_5ghz)
		return;

	if (config.band_steering_signal_threshold)
	{
		if (si->connected != STA_NOT_CONNECTED && si->band_steering.signal_threshold == NO_SIGNAL)
		{
			si->band_steering.signal_threshold = si->signal;
			MSG(DEBUG, "band steering station " MAC_ADDR_FMT " (%s) set threshold %d\n", MAC_ADDR_DATA(si->sta->addr), usteer_node_name(si->node), si->band_steering.signal_threshold);
			return;
		}

		/* Adapt signal threshold to actual signal quality */
		if (si->signal < si->band_steering.signal_threshold) {
			si->band_steering.signal_threshold--;
			MSG(DEBUG, "band steering station " MAC_ADDR_FMT " (%s) reduce threshold %d, signal: %d\n", MAC_ADDR_DATA(si->sta->addr), usteer_node_name(si->node), si->band_steering.signal_threshold, si->signal);
		}
		if (!usteer_signal_margin(si->signal, si->band_steering.signal_threshold,
					  config.band_steering_signal_threshold))
			si->band_steering.below_snr = true;
	}
	if (si->signal < usteer_snr_to_signal(si->node, config.band_steering_min_snr))
		si->band_steering.below_snr = true;
}

bool usteer_band_steering_is_target(struct usteer_local_node *ln, struct usteer_node *node)
{
	if (&ln->node == node || node->disabled || !node->rrm_nr)
		return false;

	if (strcmp(ln->node.ssid, node->ssid))
		return false;

	if (node->freq < 4000)
		return false;

	if (!usteer_policy_node_below_max_assoc(node))
		return false;
	
	/* ToDo: Skip nodes with active load-kick */
	
	return true;
 }


static bool usteer_band_steering_has_target_iface(struct usteer_local_node *ln)
{
	struct usteer_node *node;

	for_each_local_node(node) {
		if (usteer_band_steering_is_target(ln, node))
			return true;
	}

	return false;
}

void usteer_band_steering_perform_steer(struct usteer_local_node *ln)
{
	unsigned int min_count = DIV_ROUND_UP(config.band_steering_interval, config.local_sta_update);
	struct sta_info *si;
	uint32_t disassoc_timer;
	uint32_t validity_period;

	if (!config.band_steering_interval)
		return;

	/* Band-Steering is only available on 2.4 GHz interfaces */
	if (ln->node.disabled || ln->node.freq <= 0 || ln->node.freq >= 4000)
		return;

	/* Check if we have an interface we can steer to */
	if (!usteer_band_steering_has_target_iface(ln))
		return;

	/* Only steer every interval */
	if (ln->band_steering_interval < min_count) {
		ln->band_steering_interval++;
		return;
	}

	ln->band_steering_interval = 0;

	list_for_each_entry(si, &ln->node.sta_info, node_list) {
		uint64_t remaining;
		if (!config.band_steering_interval)
			break;
		si->diag_band_time = current_time;
		/* Check if client supports 5Ghz */
		if (!si->sta->seen_5ghz || si->signal == NO_SIGNAL) {
			si->diag_band = si->signal == NO_SIGNAL ? DIAG_UNKNOWN_SIGNAL : DIAG_NO_5GHZ_EVIDENCE;
			continue;
		}

		si->diag_band = usteer_policy_roam_reason(si, &remaining);
		if (si->diag_band != DIAG_ELIGIBLE)
			continue;

		/* Skip clients with insufficient SNR-state */
		if (si->band_steering.below_snr) {
			si->diag_band = DIAG_BELOW_THRESHOLD;
			si->band_steering.below_snr = false;
			continue;
		}

		/* Skip if in validity period */
		if (current_time < si->roam_transition_request_validity_end)
			continue;

		if (si->bss_transition) {
			uint64_t epoch = si->association_epoch;
			uint64_t generation = usteer_policy_config_generation;
			uint64_t deadline = usteer_deadline(current_time, config.roam_kick_delay);
			uint32_t aggression = si->sta->aggressiveness;
			int interval = usteer_local_node_get_beacon_interval(ln);
			bool imminent = aggression >= 2;
			int ret;

			validity_period = usteer_btm_validity(interval);
			disassoc_timer = aggression >= 3 ?
				usteer_btm_timer(current_time, deadline, interval) : 0;
			ret = usteer_ubus_band_steering_request(si, 0, imminent,
				disassoc_timer, true, validity_period);
			if (!usteer_assoc_unchanged(si, epoch))
				continue;
			si->diag_band = ret ? DIAG_RPC_FAILED : DIAG_RPC_OK;
			/* Rate-limit failed requests too; never arm a kick on failure. */
			si->roam_transition_request_validity_end = usteer_deadline(current_time, 10000);
			/* The transmitted BTM, not a later policy, must authorize
			 * a delayed local kick. Keep cooldown for actual RPCs. */
			if (!ret && si->bss_transition && aggression == 4 &&
			    si->sta->aggressiveness == aggression &&
			    generation == usteer_policy_config_generation &&
			    config.band_steering_interval) {
				si->kick_time = deadline;
				si->kick_origin = USTEER_KICK_BAND;
			}
		} else {
			si->diag_band = DIAG_NO_BTM_SUPPORT;
		}

		si->band_steering.below_snr = false;
	}
}
