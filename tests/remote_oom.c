/* SPDX-License-Identifier: GPL-2.0-only */
/* Native fault-injection of real remote update helpers; no sockets or RF. */
#include "../remote.c"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static bool fail_calloc, fail_strdup;
static unsigned int realloc_calls, fail_realloc_at;
void *__real_calloc(size_t n, size_t size);
void *__wrap_calloc(size_t n, size_t size)
{
    if (fail_calloc) {
        fail_calloc = false;
        return NULL;
    }
    return __real_calloc(n, size);
}
char *__real_strdup(const char *s);
char *__wrap_strdup(const char *s)
{
    if (fail_strdup) {
        fail_strdup = false;
        return NULL;
    }
    return __real_strdup(s);
}
void *__real_realloc(void *p, size_t n);
void *__wrap_realloc(void *p, size_t n)
{
    realloc_calls++;
    if (fail_realloc_at && realloc_calls == fail_realloc_at)
        return NULL;
    return __real_realloc(p, n);
}

/* Compose precisely the nested blob AP announcement understood by parse.c. */
static struct blob_buf make_node(unsigned int revision, bool partial_channel)
{
    struct blob_buf b = {};
    uint8_t bssid[6] = { 2, 0, 0, 0, 0, (uint8_t)revision };
    void *node, *rrm, *array, *info, *stations;

    assert(!blob_buf_init(&b, 0));
    node = blob_nest_start(&b, 0);
    assert(node);
    assert(blob_put_string(&b, APMSG_NODE_NAME, "test-remote"));
    assert(blob_put_string(&b, APMSG_NODE_SSID, "lab"));
    assert(blob_put_int32(&b, APMSG_NODE_FREQ, revision == 1 ? 2462 : 5745));
    assert(blob_put_int32(&b, APMSG_NODE_N_ASSOC, 0));
    assert(blob_put_int32(&b, APMSG_NODE_CHANNEL, revision == 1 ? 11 : 149));
    if (!partial_channel)
        assert(blob_put_int32(&b, APMSG_NODE_OP_CLASS, revision == 1 ? 81 : 124));
    assert(blob_put(&b, APMSG_NODE_BSSID, bssid, 6));
    stations = blob_nest_start(&b, APMSG_NODE_STATIONS);
    assert(stations);
    blob_nest_end(&b, stations);
    rrm = blob_nest_start(&b, APMSG_NODE_RRM_NR);
    assert(rrm);
    array = blobmsg_open_array(&b, "");
    assert(array);
    assert(!blobmsg_add_string(&b, NULL, revision == 1 ? "old-neighbor" : "new-neighbor"));
    blobmsg_close_array(&b, array);
    blob_nest_end(&b, rrm);
    info = blob_nest_start(&b, APMSG_NODE_NODE_INFO);
    assert(info);
    assert(blob_put_int32(&b, 0, revision));
    blob_nest_end(&b, info);
    blob_nest_end(&b, node);
    return b;
}

int main(void)
{
    struct usteer_remote_host *host;
    struct usteer_remote_node *node;
    struct apmsg_node parsed = {};
    struct blob_buf old, newer;
    uint64_t generation;
    unsigned int i;
    void *old_rrm, *old_info;

    uloop_init();
    usteer_init_defaults();
    current_time = 1000000;
    config.local_mode = true;
    assert(list_empty(&remote_nodes) && avl_is_empty(&remote_hosts));

    fail_strdup = true;
    assert(!interface_get_host("192.0.2.1", 7) && !fail_strdup);
    assert(avl_is_empty(&remote_hosts));
    fail_calloc = true;
    assert(!interface_get_host("192.0.2.1", 7) && !fail_calloc);
    assert(avl_is_empty(&remote_hosts));
    host = interface_get_host("192.0.2.1", 7);
    assert(host && !strcmp(host->addr, "192.0.2.1"));
    fail_strdup = true;
    assert(!interface_get_host("192.0.2.2", 7) && !fail_strdup);
    assert(!strcmp(host->addr, "192.0.2.1"));

    old = make_node(1, false);
    newer = make_node(2, true);
    assert(parse_apmsg_node(&parsed, blob_data(old.head)));
    assert(parsed.rrm_nr && parsed.node_info && parsed.channel == 11 && parsed.op_class == 81);
    assert(parse_apmsg_node(&parsed, blob_data(newer.head)));
    assert(parsed.rrm_nr && parsed.node_info);
    assert(parsed.channel == 0 && parsed.op_class == 0);

    for (i = 1; i <= 2; i++) {
        realloc_calls = 0;
        fail_realloc_at = i;
        interface_add_node(host, blob_data(old.head));
        fail_realloc_at = 0;
        assert(realloc_calls == i);
        assert(list_empty(&remote_nodes));
    }
    interface_add_node(host, blob_data(old.head));
    assert(!list_empty(&remote_nodes));
    node = list_first_entry(&remote_nodes, struct usteer_remote_node, list);
    assert(node->node.freq == 2462 && node->node.channel == 11 &&
           node->node.op_class == 81 && node->node.rrm_nr && node->node.node_info);
    old_rrm = node->node.rrm_nr;
    old_info = node->node.node_info;
    generation = node->node.telemetry_context;
    node->check = 9;

    for (i = 1; i <= 2; i++) {
        realloc_calls = 0;
        fail_realloc_at = i;
        interface_add_node(host, blob_data(newer.head));
        fail_realloc_at = 0;
        assert(realloc_calls == i);
        assert(node->check == 9 && node->node.freq == 2462);
        assert(node->node.rrm_nr == old_rrm && node->node.node_info == old_info);
        assert(node->node.telemetry_context == generation);
    }
    interface_add_node(host, blob_data(newer.head));
    assert(node->check == 0 && node->node.freq == 5745);
    assert(node->node.channel == 0 && node->node.op_class == 0);
    assert(node->node.telemetry_context != generation);
    assert(node->node.rrm_nr && node->node.node_info);
    assert(node->node.rrm_nr != old_rrm || node->node.node_info != old_info);

    blob_buf_free(&old);
    blob_buf_free(&newer);
    remote_node_free(node);
    assert(list_empty(&remote_nodes) && avl_is_empty(&remote_hosts));
    uloop_done();
    puts("PASS: remote A04 OOM staging, host allocation, partial channel and recovery");
    return 0;
}
