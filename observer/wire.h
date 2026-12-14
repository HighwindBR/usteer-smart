/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_OBSERVER_WIRE_H
#define USTEER_OBSERVER_WIRE_H
#include "snapshot.h"
#include <stddef.h>

#define OBS_WIRE_REQUEST_MAX 256u
/* Private fixture-only wire adapter. No ubus object/method, no ACL grant,
 * no daemon authority or evaluation callback. Input is one raw root blob
 * (id 0, not extended) with exact independently bounded received length.
 * Buffers must not overlap inputs or store. */
struct obs_wire_response {
    size_t used;
    union {
        uint32_t alignment;
        unsigned char bytes[OBS_RESPONSE_BUDGET];
    } payload;
};
bool obs_wire_parse(const void *data,size_t len,struct obs_page_request *out);
/* authorized MUST come from trusted external authorization, never from
 * request fields. This boolean is a fixture gate, NOT actual ACL evidence.
 * All errors clear the entire response. No alloc, no partial reply.
 * capacity is caller's bound <=OBS_RESPONSE_BUDGET; no buffer growth.
 * Only a const typed snapshot read, no evaluation or state changes. */
enum obs_snapshot_status obs_wire_read(const struct obs_snapshot_store *s,
    const void *data,size_t len,uint64_t now,bool authorized,size_t capacity,
    struct obs_wire_response *out);
#endif
