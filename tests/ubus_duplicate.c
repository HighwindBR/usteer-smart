/* SPDX-License-Identifier: GPL-2.0-only */
#include <libubus.h>
#include <libubox/blobmsg.h>
#include <stdio.h>

int main(int argc, char **argv)
{
	struct ubus_context *ctx;
	struct blob_buf b = {};
	uint32_t id;
	int rc;
	if (argc != 2)
		return 99;
	ctx = ubus_connect(argv[1]);
	if (!ctx)
		return 99;
	if (ubus_lookup_id(ctx, "usteer", &id)) {
		ubus_free(ctx);
		return 99;
	}
	blob_buf_init(&b, 0);
	blobmsg_add_u32(&b, "aggressiveness", 0);
	blobmsg_add_u32(&b, "aggressiveness", 1);
	rc = ubus_invoke(ctx, id, "update_config", b.head, NULL, NULL, 3000);
	printf("duplicate config RPC status=%d\n", rc);
	if (rc != UBUS_STATUS_INVALID_ARGUMENT) {
		blob_buf_free(&b); ubus_free(ctx); return 1;
	}
	blob_buf_init(&b, 0);
	blobmsg_add_u32(&b, "limit", 1);
	blobmsg_add_u32(&b, "limit", 2);
	rc = ubus_invoke(ctx, id, "get_telemetry", b.head, NULL, NULL, 3000);
	printf("duplicate telemetry RPC status=%d\n", rc);
	blob_buf_free(&b);
	ubus_free(ctx);
	return rc == UBUS_STATUS_INVALID_ARGUMENT ? 0 : 1;
}
