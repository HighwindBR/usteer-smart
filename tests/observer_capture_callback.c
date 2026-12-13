/* SPDX-License-Identifier: GPL-2.0-only */
/* Exercise the actual callback with synthetic client tables, no daemon main,
 * ubus connection, radio or operational configuration. */
#include "../usteer.h"
#include <assert.h>
#include <stdio.h>

static size_t fail_size;
static bool fail_next_ap_alloc;
static unsigned int failures;

/* calloc_a delegates to shared libubox's __calloc_a, so --wrap=calloc
 * does not intercept its internal allocation. Inject at the exact
 * local_node.c call boundary only; normal calls use pinned libubox. */
static void *fixture_ap_alloc(size_t len, char **name, size_t extra)
{
    if (fail_next_ap_alloc) {
        fail_next_ap_alloc = false;
        ++failures;
        return NULL;
    }
    return __calloc_a(len, name, extra, NULL);
}
#undef calloc_a
#define calloc_a(len, name, extra) fixture_ap_alloc(len, name, extra)
#define USTEER_OBSERVER_FIXTURE_DIRECT 1
#include "../local_node.c"
#undef calloc_a
void *__real_calloc(size_t n, size_t size);
void *__wrap_calloc(size_t n, size_t size);
void *__wrap_calloc(size_t n, size_t size)
{
    if (fail_size && n == 1 && size == fail_size) {
        fail_size = 0;
        failures++;
        return NULL;
    }
    return __real_calloc(n, size);
}
static void run_rows(struct usteer_local_node *ln, unsigned int count,
    bool duplicate, bool malformed, bool assoc)
{
    struct blob_buf msg = {};
    struct blob_attr *cl;
    int rem;
    assert(!blob_buf_init(&msg, 0));
    void *clients = blobmsg_open_table(&msg, "clients");
    assert(clients);
    for (unsigned int i = 0; i < count; ++i) {
        char key[18];
        assert(snprintf(key, sizeof(key), "02:00:00:00:00:%02x", duplicate ? 1u : i+1u) == 17);
        void *row = blobmsg_open_table(&msg, key);
        assert(row);
        assert(!blobmsg_add_u8(&msg, "assoc", assoc));
        if (malformed && i == count-1u)
            assert(!blobmsg_add_u8(&msg, "assoc", !assoc));
        blobmsg_close_table(&msg, row);
    }
    blobmsg_close_table(&msg, clients);
    blob_for_each_attr(cl, msg.head, rem) {
        usteer_local_node_set_assoc(ln, cl, 0, true);
        break;
    }
    blob_buf_free(&msg);
}
static void erased(void)
{
    const unsigned char *p = (const unsigned char *)observer_coverage.rows;
    for (size_t i = 0; i < sizeof(observer_coverage.rows); ++i)
        assert(!p[i]);
    assert(!observer_coverage.active);
}
static void reset_node(struct usteer_local_node *ln)
{
    usteer_sta_node_cleanup(&ln->node);
    assert(list_empty(&ln->node.sta_info));
}
static bool reentered, change_context;
static void update_hook(struct usteer_node *node, struct sta_info *si)
{
    (void)si;
    if (change_context) {
        change_context = false;
        usteer_telemetry_context_changed(node);
        return;
    }
    if (!reentered) {
        reentered = true;
        struct usteer_local_node *ln = container_of(node, struct usteer_local_node, node);
        run_rows(ln, 1, false, false, true);
    }
}
int main(void)
{
    struct usteer_local_node ln = {};
    struct usteer_node_handler hook = { .update_sta = update_hook };
    usteer_init_defaults();
    config.local_mode = true;
    config.syslog = false;
    uloop_init();
    INIT_LIST_HEAD(&ln.node.sta_info);
    INIT_LIST_HEAD(&ln.node.measurements);
    INIT_LIST_HEAD(&ln.bss_tm_queries);
    ln.node.avl.key = "hostapd.synthetic-coverage";
    ln.node.type = NODE_TYPE_LOCAL;
    ln.node.freq = 2462;
    usteer_telemetry_context_changed(&ln.node);
    run_rows(&ln, 2, false, false, true);
    assert(observer_coverage.result == OBS_COV_DISABLED && ln.node.n_assoc == 2);
    obs_coverage_enable(&observer_coverage, true);
    run_rows(&ln, 2, false, false, true);
    assert(observer_coverage.result == OBS_COV_ROWS_OK && observer_coverage.validated == 2 &&
        observer_coverage.processed == 2 && observer_coverage.associated == 2 && ln.node.n_assoc == 2);
    erased();
    run_rows(&ln, 2, false, true, true);
    assert(observer_coverage.result == OBS_COV_INCOMPLETE && ln.node.n_assoc == 2);
    erased();
    run_rows(&ln, 2, true, false, true);
    assert(observer_coverage.result == OBS_COV_INCOMPLETE);
    erased();
    reset_node(&ln);
    puts("PASS real callback complete rows, disabled control, malformed and duplicate refusal");

    for (unsigned int i = 0; i < 2; ++i) {
        fail_size = i ? sizeof(struct sta_info) : sizeof(struct sta);
        run_rows(&ln, 2, false, false, true);
        assert(!fail_size && failures == i+1u && ln.node.n_assoc == 1);
        assert(observer_coverage.result == OBS_COV_INCOMPLETE &&
            observer_coverage.validated == 2 && observer_coverage.processed == 1);
        erased();
        reset_node(&ln);
    }
    run_rows(&ln, 2, false, false, true);
    assert(observer_coverage.result == OBS_COV_ROWS_OK && ln.node.n_assoc == 2);
    reset_node(&ln);
    puts("PASS real STA and STA-info OOM retain legacy partial outcome, Observer refuses coverage");

    run_rows(&ln, 64, false, false, true);
    assert(observer_coverage.result == OBS_COV_ROWS_OK && ln.node.n_assoc == 64);
    run_rows(&ln, 65, false, false, true);
    assert(observer_coverage.result == OBS_COV_INCOMPLETE && ln.node.n_assoc == 65);
    erased();
    run_rows(&ln, 0, false, false, false);
    assert(observer_coverage.result == OBS_COV_ROWS_OK && !ln.node.n_assoc);
    reset_node(&ln);
    puts("PASS real callback bounded rows without truncating legacy processing, empty census row accounting");

    list_add(&hook.list, &node_handlers);
    run_rows(&ln, 1, false, false, true);
    assert(reentered && observer_coverage.result == OBS_COV_INCOMPLETE);
    erased();
    change_context = true;
    run_rows(&ln, 1, false, false, true);
    assert(!change_context && observer_coverage.result == OBS_COV_INCOMPLETE);
    erased();
    list_del(&hook.list);
    run_rows(&ln, 1, false, false, true);
    assert(observer_coverage.result == OBS_COV_ROWS_OK);
    usteer_local_node_list_cb(&ln.req, 0, NULL);
    assert(observer_coverage.result == OBS_COV_INCOMPLETE);
    reset_node(&ln);
    obs_coverage_enable(&observer_coverage, false);
    uloop_done();
    puts("PASS real nested callback, changed AP context, missing outer payload and retry");
    return 0;
}
