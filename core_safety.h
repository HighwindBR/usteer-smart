/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_CORE_SAFETY_H
#define USTEER_CORE_SAFETY_H
#include <libubox/blobmsg.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

/* Validate all attributes, reject duplicate known names and wrong wire types.
 * Unknown valid fields are allowed for hostapd forward compatibility. */
static inline bool usteer_parse_fields(const struct blobmsg_policy *policy,
	unsigned int n, struct blob_attr **tb, void *data, unsigned int len)
{
	struct blob_attr *cur;
	unsigned int i, rem = len;
	memset(tb, 0, n * sizeof(*tb));
	__blob_for_each_attr(cur, data, rem) {
		if (!blobmsg_check_attr_len(cur, true, rem))
			return false;
		for (i = 0; i < n; i++) {
			if (strcmp(policy[i].name, blobmsg_name(cur)))
				continue;
			if (tb[i] || blobmsg_type(cur) != policy[i].type)
				return false;
			tb[i] = cur;
			break;
		}
	}
	return rem == 0;
}

/* hostapd exports capability octets as an array of INT32, not raw bytes.
 * Validate the entire array before publishing any capability. */
static inline bool usteer_capability_octet(struct blob_attr *array,
	unsigned int index, uint8_t *value)
{
	struct blob_attr *cur;
	unsigned int i = 0, rem;
	uint8_t v = 0;
	if (!array || blobmsg_type(array) != BLOBMSG_TYPE_ARRAY)
		return false;
	rem = blobmsg_data_len(array);
	__blob_for_each_attr(cur, blobmsg_data(array), rem) {
		if (!blobmsg_check_attr_len(cur, false, rem) ||
		    blobmsg_type(cur) != BLOBMSG_TYPE_INT32 || blobmsg_get_u32(cur) > 255 ||
		    i >= 255)
			return false;
		if (i++ == index)
			v = blobmsg_get_u32(cur);
	}
	if (rem || i <= index)
		return false;
	*value = v;
	return true;
}
#endif
