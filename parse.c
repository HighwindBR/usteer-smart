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

#include "usteer.h"
#include "remote.h"

/* Native multicast wire preflight: validate exact received sizes before any
 * unchecked blob iterator or blob_parse() touches the datagram. */
enum wire_scope { WIRE_PACKET, WIRE_NODES, WIRE_NODE, WIRE_STATIONS, WIRE_STA };

static bool wire_fits(const struct blob_attr *a, size_t avail)
{
    size_t raw;
    if (avail < sizeof(*a)) return false;
    raw = blob_raw_len(a);
    return raw >= sizeof(*a) && raw <= avail && blob_pad_len(a) <= avail;
}

/* Container is native, except that nested blobmsg children have extended
 * headers. Check all children and their complete byte extents. */
static bool wire_blobmsg_children(const struct blob_attr *parent, bool named,
                                   unsigned int depth)
{
    const uint8_t *p;
    size_t rem;
    if (depth > 8) return false;
    if (blob_is_extended(parent)) {
        p = blobmsg_data(parent);
        rem = blobmsg_data_len(parent);
    } else {
        p = blob_data(parent);
        rem = blob_len(parent);
    }
    while (rem) {
        const struct blob_attr *a = (const struct blob_attr *)p;
        size_t pad;
        if (!wire_fits(a, rem) || !blobmsg_check_attr_len(a, named, rem))
            return false;
        if (blobmsg_type(a) == BLOBMSG_TYPE_ARRAY ||
            blobmsg_type(a) == BLOBMSG_TYPE_TABLE) {
            if (!wire_blobmsg_children(a, blobmsg_type(a) == BLOBMSG_TYPE_TABLE, depth + 1))
                return false;
        }
        pad = blob_pad_len(a);
        p += pad;
        rem -= pad;
    }
    return true;
}

static bool wire_rrm(const struct blob_attr *outer)
{
    const struct blob_attr *a;
    size_t len = blob_len(outer);
    if (len < sizeof(struct blob_attr)) return false;
    a = blob_data(outer);
    return wire_fits(a, len) && blob_pad_len(a) == len &&
        blobmsg_check_attr_len(a, false, len) &&
        blobmsg_type(a) == BLOBMSG_TYPE_ARRAY &&
        wire_blobmsg_children(a, false, 0);
}

static int wire_type(enum wire_scope scope, unsigned int id)
{
    static const int head[] = {
        [APMSG_ID]=BLOB_ATTR_INT32, [APMSG_SEQ]=BLOB_ATTR_INT32,
        [APMSG_NODES]=BLOB_ATTR_NESTED, [APMSG_HOST_INFO]=BLOB_ATTR_NESTED,
    };
    static const int node[] = {
        [APMSG_NODE_NAME]=BLOB_ATTR_STRING, [APMSG_NODE_FREQ]=BLOB_ATTR_INT32,
        [APMSG_NODE_N_ASSOC]=BLOB_ATTR_INT32,
        [APMSG_NODE_STATIONS]=BLOB_ATTR_NESTED,
        [APMSG_NODE_NOISE]=BLOB_ATTR_INT32,
        [APMSG_NODE_LOAD]=BLOB_ATTR_INT32,
        [APMSG_NODE_SSID]=BLOB_ATTR_STRING,
        [APMSG_NODE_MAX_ASSOC]=BLOB_ATTR_INT32,
        [APMSG_NODE_RRM_NR]=BLOB_ATTR_NESTED,
        [APMSG_NODE_NODE_INFO]=BLOB_ATTR_NESTED,
        [APMSG_NODE_BSSID]=BLOB_ATTR_BINARY,
        [APMSG_NODE_CHANNEL]=BLOB_ATTR_INT32,
        [APMSG_NODE_OP_CLASS]=BLOB_ATTR_INT32,
    };
    static const int sta[] = {
        [APMSG_STA_ADDR]=BLOB_ATTR_BINARY,
        [APMSG_STA_SIGNAL]=BLOB_ATTR_INT32,
        [APMSG_STA_TIMEOUT]=BLOB_ATTR_INT32,
        [APMSG_STA_SEEN]=BLOB_ATTR_INT32,
        [APMSG_STA_CONNECTED]=BLOB_ATTR_INT8,
        [APMSG_STA_SEEN_2GHZ]=BLOB_ATTR_INT8,
        [APMSG_STA_SEEN_5GHZ]=BLOB_ATTR_INT8,
        [APMSG_STA_LAST_CONNECTED]=BLOB_ATTR_INT32,
    };
    switch(scope) {
    case WIRE_PACKET: return id < ARRAY_SIZE(head) ? head[id] : -1;
    case WIRE_NODE: return id < ARRAY_SIZE(node) ? node[id] : -1;
    case WIRE_STA: return id < ARRAY_SIZE(sta) ? sta[id] : -1;
    case WIRE_NODES:
    case WIRE_STATIONS: return id == 0 ? BLOB_ATTR_NESTED : -2;
    }
    return -2;
}

static bool wire_children(const struct blob_attr *parent, enum wire_scope scope)
{
    const uint8_t *p = blob_data(parent);
    size_t rem = blob_len(parent);
    uint32_t seen = 0;
    while (rem) {
        const struct blob_attr *a = (const struct blob_attr *)p;
        size_t pad;
        unsigned int id;
        int type;
        if (!wire_fits(a, rem) || blob_is_extended(a)) return false;
        id = blob_id(a);
        type = wire_type(scope, id);
        if (type == -2 ||
            (type >= 0 && !blob_check_type(blob_data(a), blob_len(a), type)))
            return false;
        if (scope != WIRE_NODES && scope != WIRE_STATIONS && id < 32) {
            if (seen & (1U << id)) return false;
            seen |= 1U << id;
        }
        if (scope == WIRE_PACKET && id == APMSG_NODES) {
            if (!wire_children(a, WIRE_NODES)) return false;
        } else if (scope == WIRE_PACKET && id == APMSG_HOST_INFO) {
            if (!wire_blobmsg_children(a, true, 0)) return false;
        } else if (scope == WIRE_NODES) {
            if (!wire_children(a, WIRE_NODE)) return false;
        } else if (scope == WIRE_NODE && id == APMSG_NODE_STATIONS) {
            if (!wire_children(a, WIRE_STATIONS)) return false;
        } else if (scope == WIRE_NODE && id == APMSG_NODE_RRM_NR) {
            if (!wire_rrm(a)) return false;
        } else if (scope == WIRE_NODE && id == APMSG_NODE_NODE_INFO) {
            if (!wire_blobmsg_children(a, true, 0)) return false;
        } else if (scope == WIRE_STATIONS) {
            if (!wire_children(a, WIRE_STA)) return false;
        }
        pad = blob_pad_len(a);
        p += pad;
        rem -= pad;
    }
    return true;
}

bool usteer_apmsg_validate(const void *data, size_t len)
{
    const struct blob_attr *root = data;
    if (!data || len < sizeof(*root) || len > APMGR_BUFLEN ||
        !wire_fits(root, len) || blob_pad_len(root) != len ||
        blob_is_extended(root) || blob_id(root) != 0)
        return false;
    return wire_children(root, WIRE_PACKET);
}

bool parse_apmsg(struct apmsg *msg, struct blob_attr *data)
{
	static const struct blob_attr_info policy[__APMSG_MAX] = {
		[APMSG_ID] = { .type = BLOB_ATTR_INT32 },
		[APMSG_SEQ] = { .type = BLOB_ATTR_INT32 },
		[APMSG_NODES] = { .type = BLOB_ATTR_NESTED },
		[APMSG_HOST_INFO] = { .type = BLOB_ATTR_NESTED },
	};
	struct blob_attr *tb[__APMSG_MAX];

	blob_parse(data, tb, policy, __APMSG_MAX);
	if (!tb[APMSG_ID] || !tb[APMSG_SEQ] || !tb[APMSG_NODES])
		return false;

	msg->id = blob_get_int32(tb[APMSG_ID]);
	msg->seq = blob_get_int32(tb[APMSG_SEQ]);
	msg->nodes = tb[APMSG_NODES];
	msg->host_info = tb[APMSG_HOST_INFO];

	return true;
}

static int
get_int32(struct blob_attr *attr)
{
	if (!attr)
		return 0;

	return blob_get_int32(attr);
}

bool parse_apmsg_node(struct apmsg_node *msg, struct blob_attr *data)
{
	static const struct blob_attr_info policy[__APMSG_NODE_MAX] = {
		[APMSG_NODE_NAME] = { .type = BLOB_ATTR_STRING },
		[APMSG_NODE_SSID] = { .type = BLOB_ATTR_STRING },
		[APMSG_NODE_BSSID] = { .type = BLOB_ATTR_BINARY },
		[APMSG_NODE_FREQ] = { .type = BLOB_ATTR_INT32 },
		[APMSG_NODE_N_ASSOC] = { .type = BLOB_ATTR_INT32 },
		[APMSG_NODE_MAX_ASSOC] = { .type = BLOB_ATTR_INT32 },
		[APMSG_NODE_STATIONS] = { .type = BLOB_ATTR_NESTED },
		[APMSG_NODE_NOISE] = { .type = BLOB_ATTR_INT32 },
		[APMSG_NODE_LOAD] = { .type = BLOB_ATTR_INT32 },
		[APMSG_NODE_RRM_NR] = { .type = BLOB_ATTR_NESTED },
		[APMSG_NODE_NODE_INFO] = { .type = BLOB_ATTR_NESTED },
		[APMSG_NODE_CHANNEL] = { .type = BLOB_ATTR_INT32 },
		[APMSG_NODE_OP_CLASS] = { .type = BLOB_ATTR_INT32 },
	};
	struct blob_attr *tb[__APMSG_NODE_MAX];
	struct blob_attr *cur;

	/* Older/partial peers may omit both channel and operating class. */
	memset(msg, 0, sizeof(*msg));
	blob_parse(data, tb, policy, __APMSG_NODE_MAX);
	if (!tb[APMSG_NODE_NAME] ||
	    !tb[APMSG_NODE_BSSID] ||
	    blob_len(tb[APMSG_NODE_BSSID]) != 6 ||
	    !tb[APMSG_NODE_FREQ] ||
	    !tb[APMSG_NODE_N_ASSOC] ||
	    !tb[APMSG_NODE_STATIONS] ||
	    !tb[APMSG_NODE_SSID])
		return false;

	msg->name = blob_data(tb[APMSG_NODE_NAME]);
	msg->n_assoc = blob_get_int32(tb[APMSG_NODE_N_ASSOC]);
	msg->freq = blob_get_int32(tb[APMSG_NODE_FREQ]);
	msg->stations = tb[APMSG_NODE_STATIONS];
	msg->ssid = blob_data(tb[APMSG_NODE_SSID]);
	msg->bssid = blob_data(tb[APMSG_NODE_BSSID]);

	msg->noise = get_int32(tb[APMSG_NODE_NOISE]);
	msg->load = get_int32(tb[APMSG_NODE_LOAD]);
	msg->max_assoc = get_int32(tb[APMSG_NODE_MAX_ASSOC]);
	msg->rrm_nr = NULL;

	if (tb[APMSG_NODE_CHANNEL] && tb[APMSG_NODE_OP_CLASS]) {
		msg->channel = blob_get_int32(tb[APMSG_NODE_CHANNEL]);
		msg->op_class = blob_get_int32(tb[APMSG_NODE_OP_CLASS]);
	}

	cur = tb[APMSG_NODE_RRM_NR];
	if (cur && blob_len(cur) >= sizeof(struct blob_attr) &&
	    blob_len(cur) >= blob_pad_len(blob_data(cur))) {
		int rem;

		msg->rrm_nr = blob_data(cur);

		blobmsg_for_each_attr(cur, msg->rrm_nr, rem) {
			if (blobmsg_check_attr(cur, false))
				continue;
			if (blobmsg_type(cur) == BLOBMSG_TYPE_STRING)
				continue;
			msg->rrm_nr = NULL;
			break;
		}

		if (msg->rrm_nr &&
		    blobmsg_type(msg->rrm_nr) != BLOBMSG_TYPE_ARRAY)
			msg->rrm_nr = NULL;
	}

	msg->node_info = tb[APMSG_NODE_NODE_INFO];

	return true;
}

bool parse_apmsg_sta(struct apmsg_sta *msg, struct blob_attr *data)
{
	static const struct blob_attr_info policy[__APMSG_STA_MAX] = {
		[APMSG_STA_ADDR] = { .type = BLOB_ATTR_BINARY },
		[APMSG_STA_SIGNAL] = { .type = BLOB_ATTR_INT32 },
		[APMSG_STA_SEEN] = { .type = BLOB_ATTR_INT32 },
		[APMSG_STA_TIMEOUT] = { .type = BLOB_ATTR_INT32 },
		[APMSG_STA_CONNECTED] = { .type = BLOB_ATTR_INT8 },
		[APMSG_STA_SEEN_2GHZ] = { .type = BLOB_ATTR_INT8 },
		[APMSG_STA_SEEN_5GHZ] = { .type = BLOB_ATTR_INT8 },
		[APMSG_STA_LAST_CONNECTED] = { .type = BLOB_ATTR_INT32 },
		[APMSG_STA_SEEN_6GHZ] = { .type = BLOB_ATTR_INT8 },
	};
	struct blob_attr *tb[__APMSG_STA_MAX];

	blob_parse(data, tb, policy, __APMSG_STA_MAX);
	if (!tb[APMSG_STA_ADDR] ||
	    !tb[APMSG_STA_SIGNAL] ||
	    !tb[APMSG_STA_SEEN] ||
	    !tb[APMSG_STA_TIMEOUT] ||
	    !tb[APMSG_STA_CONNECTED] ||
	    !tb[APMSG_STA_LAST_CONNECTED])
		return false;

	if (blob_len(tb[APMSG_STA_ADDR]) != sizeof(msg->addr))
		return false;

	memcpy(msg->addr, blob_data(tb[APMSG_STA_ADDR]), sizeof(msg->addr));
	msg->signal = blob_get_int32(tb[APMSG_STA_SIGNAL]);
	msg->seen = blob_get_int32(tb[APMSG_STA_SEEN]);
	msg->timeout = blob_get_int32(tb[APMSG_STA_TIMEOUT]);
	msg->connected = blob_get_int8(tb[APMSG_STA_CONNECTED]);
	msg->seen_2ghz = tb[APMSG_STA_SEEN_2GHZ] ? blob_get_int8(tb[APMSG_STA_SEEN_2GHZ]) : false;
	msg->seen_5ghz = tb[APMSG_STA_SEEN_5GHZ] ? blob_get_int8(tb[APMSG_STA_SEEN_5GHZ]) : false;
	msg->seen_6ghz = tb[APMSG_STA_SEEN_6GHZ] ? blob_get_int8(tb[APMSG_STA_SEEN_6GHZ]) : false;
	msg->last_connected = blob_get_int32(tb[APMSG_STA_LAST_CONNECTED]);

	return true;
}
