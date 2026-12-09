/* SPDX-License-Identifier: GPL-2.0-only */
/* Native fault-injection of real remote update helpers; no sockets or RF. */
/* calloc_a delegates to a shared-library allocator, outside --wrap=calloc.
 * Intercept its boundary only in the included production translation unit. */
#define _GNU_SOURCE
#include <stdbool.h>
#include <libubox/utils.h>
static unsigned int calloc_a_calls, fail_calloc_a_at;
#undef calloc_a
#define calloc_a(...) ((fail_calloc_a_at && ++calloc_a_calls == fail_calloc_a_at) ? (void *)0 : __calloc_a(__VA_ARGS__, NULL))
#include "../remote.c"
#undef calloc_a
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <fcntl.h>

/* Pinned uloop_run_timeout performs only one iteration for nonnegative
 * timeouts. Run the actual loop with a separate bounded stop timer. */
static void stop_lab_loop(struct uloop_timeout *t)
{
    (void)t;
    uloop_end();
}
static void run_lab_loop(int ms)
{
    struct uloop_timeout stop = { .cb = stop_lab_loop };
    assert(!uloop_timeout_set(&stop, ms));
    uloop_run();
    assert(!stop.pending);
}

static bool fail_calloc, fail_strdup;
static unsigned int memdup_calls, fail_memdup_at;
struct blob_attr *__real_blob_memdup(const struct blob_attr *a);
struct blob_attr *__wrap_blob_memdup(const struct blob_attr *a)
{
    memdup_calls++;
    if (fail_memdup_at && memdup_calls == fail_memdup_at)
        return NULL;
    return __real_blob_memdup(a);
}
static bool fail_socket;
static unsigned int socket_calls;

/* Use a real UDP descriptor bound exclusively to loopback, with an
 * ephemeral port. Never open the daemon's wildcard network listener. */
int __wrap_usock(int type, const char *host, const char *service)
{
    struct sockaddr_in addr = { .sin_family = AF_INET,
        .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    int fd;
    (void)host; (void)service;
    assert(type & USOCK_IPV4ONLY);
    socket_calls++;
    if (fail_socket) {
        fail_socket = false;
        errno = EADDRINUSE;
        return -1;
    }
    fd = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    assert(fd >= 0);
    assert(!bind(fd, (struct sockaddr *)&addr, sizeof(addr)));
    return fd;
}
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
    /* node_info is emitted by the daemon as named blobmsg fields. */
    assert(!blobmsg_add_u32(&b, "revision", revision));
    blob_nest_end(&b, info);
    blob_nest_end(&b, node);
    return b;
}


/* The full datagram has its own outer header and a list of native nodes. */
static struct blob_buf make_packet(struct blob_buf *node)
{
    struct blob_buf pkt = {};
    void *nodes;
    assert(!blob_buf_init(&pkt, 0));
    assert(blob_put_int32(&pkt, APMSG_ID, 7));
    assert(blob_put_int32(&pkt, APMSG_SEQ, 1));
    nodes = blob_nest_start(&pkt, APMSG_NODES);
    assert(nodes);
    assert(blob_put_raw(&pkt, blob_data(node->head), blob_len(node->head)));
    blob_nest_end(&pkt, nodes);
    return pkt;
}

static void test_wire_bounds(void)
{
    struct blob_buf node = make_node(1, false), pkt = make_packet(&node);
    const size_t size = blob_pad_len(pkt.head);
    uint8_t *tmp = malloc(size);
    struct interface iface = {};
    struct blob_attr *a;
    uint32_t state = 0x4a35c2d1;
    unsigned int i, j;
    int rem;

    assert(tmp && size > 32 && usteer_apmsg_validate(pkt.buf, size));
    assert(!usteer_apmsg_validate(NULL, size));
    for (i = 0; i < size; i++)
        assert(!usteer_apmsg_validate(pkt.buf, i));
    memcpy(tmp, pkt.buf, size);
    blob_set_raw_len((struct blob_attr *)tmp, 3);
    assert(!usteer_apmsg_validate(tmp, size));
    memcpy(tmp, pkt.buf, size);
    blob_set_raw_len((struct blob_attr *)tmp, size + 4);
    assert(!usteer_apmsg_validate(tmp, size));
    memcpy(tmp, pkt.buf, size);
    a = (struct blob_attr *)(tmp + sizeof(struct blob_attr));
    blob_set_raw_len(a, blob_raw_len(a) - 1);
    assert(!usteer_apmsg_validate(tmp, size));
    memcpy(tmp, pkt.buf, size);
    blob_for_each_attr(a, (struct blob_attr *)tmp, rem) {
        if (blob_id(a) == APMSG_NODES) {
            blob_set_raw_len(a, blob_raw_len(a) + 8);
            break;
        }
    }
    assert(!usteer_apmsg_validate(tmp, size));

    for (i = 0; i < 4096; i++) {
        size_t len = i % 7 == 0 ? i % size : size;
        memcpy(tmp, pkt.buf, len);
        for (j = 0; j < 1 + i % 3 && len; j++) {
            state ^= state << 13; state ^= state >> 17; state ^= state << 5;
            tmp[state % len] ^= (uint8_t)(state >> 8);
        }
        (void)usteer_apmsg_validate(tmp, len);
    }
    iface.node.avl.key = "lab-remote-test";
    config.local_mode = false;
    for (i = 0; i < sizeof(struct blob_attr); i++)
        interface_recv_msg(&iface, "192.0.2.7", tmp, i);
    config.local_mode = true;
    assert(list_empty(&remote_nodes) && avl_is_empty(&remote_hosts));
    free(tmp);
    blob_buf_free(&pkt);
    blob_buf_free(&node);
    puts("PASS: 4096 bounded remote wire mutations and short receive");
}

/* Exercise the same native serializer used for real multicast updates.
 * No sockets: a local sender emits a packet and the hardened reader parses
 * it, including host/node metadata, an RRM array and a station. */
static void test_sender_roundtrip(void)
{
    struct usteer_node node = {};
    struct sta sta = {};
    struct sta_info si = {};
    struct apmsg packet = {};
    struct apmsg_node peer = {};
    struct apmsg_sta station = {};
    struct blob_buf host = {}, info = {}, rrm = {};
    struct blob_attr *child, *item;
    unsigned int nodes = 0, stations = 0;
    int rem, station_rem;
    void *end, *array, *nested;
    const uint32_t test_id = 0x10203040;
    uint32_t prior_id = local_id;
    struct blob_attr *prior_host = host_info_blob;

    assert(!blob_buf_init(&host, 0));
    assert(!blobmsg_add_string(&host, "site", "test-lab"));
    host_info_blob = host.head;
    assert(!blob_buf_init(&info, 0));
    assert(!blobmsg_add_u32(&info, "revision", 7));
    nested = blobmsg_open_table(&info, "extra");
    assert(nested);
    assert(!blobmsg_add_string(&info, "label", "nested"));
    blobmsg_close_table(&info, nested);
    assert(!blob_buf_init(&rrm, 0));
    array = blobmsg_open_array(&rrm, "value");
    assert(array);
    assert(!blobmsg_add_string(&rrm, NULL, "neighbor-data"));
    blobmsg_close_array(&rrm, array);
    node.avl.key = "hostapd.real-serializer-test";
    strcpy(node.ssid, "compatibility-lab");
    node.type = NODE_TYPE_LOCAL;
    node.bssid[0] = 2; node.bssid[5] = 0x66;
    node.freq = 5745; node.channel = 149; node.op_class = 124;
    node.noise = -90; node.n_assoc = 1; node.max_assoc = 100;
    node.rrm_nr = blob_data(rrm.head);
    node.node_info = info.head;
    INIT_LIST_HEAD(&node.sta_info);
    INIT_LIST_HEAD(&node.measurements);
    sta.addr[0] = 2; sta.addr[5] = 0x77;
    sta.seen_2ghz = true; sta.seen_5ghz = true;
    si.sta = &sta; si.node = &node;
    si.connected = STA_CONNECTED;
    si.signal = -61;
    si.seen = current_time - 100;
    si.last_connected = current_time - 100;
    list_add_tail(&si.node_list, &node.sta_info);

    local_id = test_id;
    end = usteer_update_init();
    assert(end);
    usteer_send_node(&node, NULL);
    blob_nest_end(&buf, end);
    assert(usteer_apmsg_validate(buf.head, blob_pad_len(buf.head)));
    assert(parse_apmsg(&packet, buf.head));
    assert(packet.id == test_id && packet.host_info);
    blob_for_each_attr(child, packet.nodes, rem) {
        nodes++;
        assert(parse_apmsg_node(&peer, child));
        assert(!strcmp(peer.name, "hostapd.real-serializer-test"));
        assert(!strcmp(peer.ssid, "compatibility-lab"));
        assert(peer.rrm_nr && peer.node_info);
        assert(peer.freq == 5745 && peer.channel == 149 && peer.op_class == 124);
        assert(!memcmp(peer.bssid, node.bssid, sizeof(node.bssid)));
        blob_for_each_attr(item, peer.stations, station_rem) {
            stations++;
            assert(parse_apmsg_sta(&station, item));
            assert(!memcmp(station.addr, sta.addr, sizeof(sta.addr)));
            assert(station.signal == -61 && station.connected);
            assert(station.seen == 100);
        }
        assert(station_rem == 0);
    }
    assert(rem == 0 && nodes == 1 && stations == 1);
    list_del(&si.node_list);
    blob_buf_free(&buf);
    local_id = prior_id;
    host_info_blob = prior_host;
    blob_buf_free(&host);
    blob_buf_free(&info);
    blob_buf_free(&rrm);
    puts("PASS: actual remote sender to hardened parser with node, station, RRM and metadata");
}

/* Legacy-compatible minimal native packet: newer optional channel,
 * operating class, metadata and station fields may be absent. */
static void test_legacy_packet(void)
{
    struct blob_buf b = {}, bad = {};
    struct blob_attr *entry, *child;
    struct apmsg msg = {};
    struct apmsg_node peer = {};
    uint8_t bssid[6] = { 2, 0, 0, 0, 0, 0xaa };
    void *list, *node, *stations;
    int rem;
    unsigned int count = 0;
    assert(!blob_buf_init(&b, 0));
    assert(blob_put_int32(&b, APMSG_ID, 12));
    assert(blob_put_int32(&b, APMSG_SEQ, 7));
    list = blob_nest_start(&b, APMSG_NODES); assert(list);
    node = blob_nest_start(&b, 0); assert(node);
    assert(blob_put_string(&b, APMSG_NODE_NAME, "hostapd.legacy"));
    assert(blob_put_string(&b, APMSG_NODE_SSID, "lab"));
    assert(blob_put_int32(&b, APMSG_NODE_FREQ, 2462));
    assert(blob_put_int32(&b, APMSG_NODE_N_ASSOC, 0));
    assert(blob_put(&b, APMSG_NODE_BSSID, bssid, 6));
    stations = blob_nest_start(&b, APMSG_NODE_STATIONS); assert(stations);
    blob_nest_end(&b, stations);
    /* Unknown native attributes remain ignorable for future peers. */
    assert(blob_put_int32(&b, 28, 1234));
    blob_nest_end(&b, node);
    blob_nest_end(&b, list);
    assert(usteer_apmsg_validate(b.head, blob_pad_len(b.head)));
    assert(parse_apmsg(&msg, b.head) && msg.id == 12);
    blob_for_each_attr(entry, msg.nodes, rem) {
        count++;
        assert(parse_apmsg_node(&peer, entry));
        assert(!strcmp(peer.ssid, "lab") && peer.channel == 0 && peer.op_class == 0);
    }
    assert(count == 1 && rem == 0);

    /* Duplicate known fields cannot silently override the first value. */
    assert(!blob_buf_init(&bad, 0));
    assert(blob_put_int32(&bad, APMSG_ID, 1));
    assert(blob_put_int32(&bad, APMSG_ID, 2));
    assert(blob_put_int32(&bad, APMSG_SEQ, 3));
    list = blob_nest_start(&bad, APMSG_NODES); assert(list);
    blob_nest_end(&bad, list);
    assert(!usteer_apmsg_validate(bad.head, blob_pad_len(bad.head)));
    blob_buf_free(&bad);
    blob_buf_free(&b);
    puts("PASS: synthetic legacy optional fields, unknown extension and duplicate rejection");
}

/* Local-only transition uses an anonymous Unix socket pair, not an
 * Internet socket or a network interface. No packet leaves the fixture. */
static void test_local_mode_transition(void)
{
    struct usteer_node node = {};
    struct sta station = {};
    struct sta_info si = { .sta = &station, .node = &node };
    uint32_t seq;
    struct usteer_remote_host *host;
    struct blob_buf announcement;
    int pair[2];

    node.type = NODE_TYPE_LOCAL;
    node.avl.key = "hostapd.local-mode-lab";
    strcpy(node.ssid, "lab");
    station.addr[0] = 2;
    si.signal = -55;
    si.seen = current_time;
    assert(avl_is_empty(&interfaces.avl));
    assert(!socketpair(AF_UNIX, SOCK_DGRAM, 0, pair));
    remote_fd.fd = pair[0];
    remote_fd.cb = interface_recv_v4;
    assert(!uloop_fd_add(&remote_fd, ULOOP_READ));
    remote_timer.cb = usteer_send_update_timer;
    reload_timer.cb = usteer_reload_timer;
    assert(!uloop_timeout_set(&remote_timer, 10000));
    assert(!uloop_timeout_set(&reload_timer, 10000));

    /* Positive control: event-driven announcement uses the serializer
     * while remote mode is enabled (there are no configured interfaces). */
    config.local_mode = false;
    announcement = make_node(1, false);
    host = interface_get_host("192.0.2.7", 7);
    assert(host);
    interface_add_node(host, blob_data(announcement.head));
    assert(!list_empty(&remote_nodes));
    assert(interface_get_host("192.0.2.8", 8)); /* empty host */
    blob_buf_free(&announcement);
    seq = msg_seq;
    usteer_send_sta_update(&si);
    assert(msg_seq == seq + 1);
    puts("PASS: active event-driven remote announcement positive control");
    fflush(stdout);

    /* RED: local-only mode must suppress even event-driven serialization,
     * independently of whether interface initialization has run yet. */
    config.local_mode = true;
    seq = msg_seq;
    usteer_send_sta_update(&si);
    assert(msg_seq == seq);
    puts("PASS: local mode suppresses event-driven remote announcement");

    /* A live configuration transition must retire the previous transport
     * and pending timers immediately, not merely ignore received data. */
    (void)usteer_interface_init();
    assert(!remote_fd.registered && remote_fd.fd == -1 &&
           !remote_timer.pending && !reload_timer.pending);
    assert(list_empty(&remote_nodes) && avl_is_empty(&remote_hosts));
    errno = 0;
    assert(fcntl(pair[0], F_GETFD) == -1 && errno == EBADF);
    /* Repeated local init and stale callbacks cannot reopen or schedule. */
    assert(!usteer_interface_init());
    usteer_send_update_timer(&remote_timer);
    usteer_reload_timer(&reload_timer);
    assert(remote_fd.fd == -1 && !remote_timer.pending && !reload_timer.pending);
    assert(msg_seq == seq);
    close(pair[1]);
    blob_buf_free(&buf);
    puts("PASS: local mode purges remote nodes and empty hosts; repeated shutdown is idle");
    puts("PASS: local mode transition closes transport and cancels timers");

    /* Reactivate via actual init/reload code; only socket binding replaced. */
    config.ipv6 = false;
    config.local_mode = false;
    fail_socket = true;
    (void)usteer_interface_init();
    assert(socket_calls == 1 && !fail_socket && remote_fd.fd == -1);
    assert(!remote_fd.registered);
    assert(remote_timer.pending);
    puts("A4: failed remote bind must schedule autonomous retry");
    fflush(stdout);
    assert(reload_timer.pending);
    /* The timer must really dispatch, without another config reload.
     * Shorten its deadline only in the loopback-only lab. */
    fail_socket = true;
    assert(!uloop_timeout_set(&reload_timer, 1));
    run_lab_loop(100);
    assert(socket_calls == 2 && !fail_socket && remote_fd.fd == -1);
    assert(!remote_fd.registered && reload_timer.pending);
    assert(!uloop_timeout_set(&reload_timer, 1));
    run_lab_loop(100);
    assert(socket_calls == 3 && remote_fd.fd >= 0 && remote_fd.registered);
    assert(remote_timer.pending && !reload_timer.pending);
    puts("PASS: repeated bind failure and autonomous retry recover transport");
    assert(!usteer_interface_init());
    assert(socket_calls == 4 && remote_fd.registered && !reload_timer.pending);
    assert(list_empty(&remote_nodes) && avl_is_empty(&remote_hosts));
    seq = msg_seq;
    usteer_send_sta_update(&si);
    assert(msg_seq == seq + 1);
    /* Valid synthetic announcement is accepted only after reactivation. */
    struct interface iface = {};
    iface.node.avl.key = "lab-loopback";
    announcement = make_node(1, false);
    struct blob_buf packet = make_packet(&announcement);
    uint32_t id = local_id;
    local_id = 8; /* packet sender is 7; avoid random self-ID collision */
    interface_recv_msg(&iface, "127.0.0.1", packet.head, blob_pad_len(packet.head));
    assert(!list_empty(&remote_nodes));
    config.local_mode = true;
    assert(!usteer_interface_init());
    assert(remote_fd.fd == -1 && !remote_timer.pending);
    interface_recv_msg(&iface, "127.0.0.1", packet.head, blob_pad_len(packet.head));
    assert(list_empty(&remote_nodes) && avl_is_empty(&remote_hosts));
    /* Local mode must cancel a retry which is still pending. */
    config.local_mode = false;
    fail_socket = true;
    assert(!usteer_interface_init());
    assert(socket_calls == 5 && reload_timer.pending && remote_fd.fd == -1);
    assert(!uloop_timeout_set(&reload_timer, 1));
    config.local_mode = true;
    assert(!usteer_interface_init());
    assert(!reload_timer.pending && !remote_timer.pending && remote_fd.fd == -1);
    run_lab_loop(20);
    assert(socket_calls == 5 && !remote_fd.registered);
    puts("PASS: local mode cancels remote retry without reopening transport");
    local_id = id;
    blob_buf_free(&packet);
    blob_buf_free(&announcement);
    blob_buf_free(&buf);
    puts("PASS: remote init failure, explicit recovery, active receive and local receive suppression");
}

/* A6: the config RPC must reject allocation failure before changing
 * scalar configuration, interface membership or policy generation. */
static void test_config_interface_oom(void)
{
    struct blob_buf initial = {}, next = {};
    void *a;
    struct interface *iface;
    uint64_t generation;
    unsigned int calls;
    int ret;

    assert(!blob_buf_init(&initial, 0));
    assert(!blobmsg_add_u8(&initial, "local_mode", true));
    assert(!blobmsg_add_u32(&initial, "aggressiveness", 0));
    a = blobmsg_open_array(&initial, "interfaces");
    assert(a && !blobmsg_add_string(&initial, NULL, "lab-old"));
    blobmsg_close_array(&initial, a);
    assert(!usteer_config_apply(initial.head, true, false));
    assert(interfaces.avl.count == 1);
    iface = vlist_find(&interfaces, "lab-old", iface, node);
    assert(iface);
    generation = usteer_policy_config_generation;
    calls = socket_calls;

    assert(!blob_buf_init(&next, 0));
    assert(!blobmsg_add_u8(&next, "local_mode", true));
    assert(!blobmsg_add_u32(&next, "aggressiveness", 2));
    a = blobmsg_open_array(&next, "interfaces");
    assert(a && !blobmsg_add_string(&next, NULL, "lab-new"));
    blobmsg_close_array(&next, a);
    calloc_a_calls = 0;
    fail_calloc_a_at = 1;
    ret = usteer_config_apply(next.head, true, false);
    fail_calloc_a_at = 0;
    assert(calloc_a_calls == 1);
    printf("A6: config interface allocation failure returns %d\n", ret);
    fflush(stdout);
    assert(ret != 0);
    assert(config.aggressiveness == 0 && config.local_mode);
    assert(usteer_policy_config_generation == generation);
    assert(interfaces.avl.count == 1);
    assert(vlist_find(&interfaces, "lab-old", iface, node) == iface);
    assert(socket_calls == calls && !remote_timer.pending && remote_fd.fd == -1);

    assert(!usteer_config_apply(next.head, true, false));
    assert(config.aggressiveness == 2 && interfaces.avl.count == 1);
    assert(vlist_find(&interfaces, "lab-new", iface, node));
    vlist_update(&interfaces);
    vlist_flush(&interfaces);
    blob_buf_free(&initial);
    blob_buf_free(&next);
    puts("PASS: config interface allocation rejection is atomic and recovery succeeds");
}

/* Verify all resource-owning callbacks participate in the same transaction.
 * These tests target real libubox allocations through the daemon objects. */
static void assert_script(const char *expected)
{
    struct blob_buf b = {};
    struct blob_attr *a = NULL, *cur;
    int rem;
    assert(!blob_buf_init(&b, 0));
    config_get_node_up_script(&b);
    blobmsg_for_each_attr(cur, b.head, rem) {
        if (!strcmp(blobmsg_name(cur), "node_up_script"))
            a = cur;
    }
    assert(a && !strcmp(blobmsg_get_string(a), expected));
    blob_buf_free(&b);
}

static void test_config_resource_oom(void)
{
    struct blob_buf initial = {}, next = {};
    struct blob_attr *ssid, *mac;
    struct interface *iface;
    uint64_t generation;
    unsigned int sockets;
    void *arr;
    int full, fault, ret;

    assert(!blob_buf_init(&initial, 0));
    assert(!blobmsg_add_u8(&initial, "local_mode", true));
    assert(!blobmsg_add_u32(&initial, "aggressiveness", 0));
    arr = blobmsg_open_array(&initial, "interfaces");
    assert(arr && !blobmsg_add_string(&initial, NULL, "lab-orig"));
    blobmsg_close_array(&initial, arr);
    arr = blobmsg_open_array(&initial, "ssid_list");
    assert(arr && !blobmsg_add_string(&initial, NULL, "ssid-orig"));
    blobmsg_close_array(&initial, arr);
    arr = blobmsg_open_array(&initial, "aggressiveness_mac_list");
    assert(arr && !blobmsg_add_string(&initial, NULL, "02:00:00:00:00:01,1"));
    blobmsg_close_array(&initial, arr);
    assert(!blobmsg_add_string(&initial, "node_up_script", "/bin/true"));

    assert(!blob_buf_init(&next, 0));
    assert(!blobmsg_add_u8(&next, "local_mode", true));
    assert(!blobmsg_add_u32(&next, "aggressiveness", 2));
    arr = blobmsg_open_array(&next, "interfaces");
    assert(arr && !blobmsg_add_string(&next, NULL, "lab-next0"));
    assert(!blobmsg_add_string(&next, NULL, "lab-next1"));
    blobmsg_close_array(&next, arr);
    arr = blobmsg_open_array(&next, "ssid_list");
    assert(arr && !blobmsg_add_string(&next, NULL, "ssid-next"));
    blobmsg_close_array(&next, arr);
    arr = blobmsg_open_array(&next, "aggressiveness_mac_list");
    assert(arr && !blobmsg_add_string(&next, NULL, "02:00:00:00:00:01,2"));
    blobmsg_close_array(&next, arr);
    assert(!blobmsg_add_string(&next, "node_up_script", "/bin/false"));

    for (full = 0; full <= 1; full++) {
        for (fault = 0; fault < 5; fault++) {
            assert(!usteer_config_apply(initial.head, true, false));
            assert(interfaces.avl.count == 1);
            iface = vlist_find(&interfaces, "lab-orig", iface, node);
            assert(iface);
            assert_script("/bin/true");
            ssid = config.ssid_list;
            mac = config.aggressiveness_mac_list;
            assert(ssid && mac);
            generation = usteer_policy_config_generation;
            sockets = socket_calls;
            memdup_calls = calloc_a_calls = 0;
            fail_memdup_at = fault == 0 ? 1 : fault == 1 ? 2 : 0;
            fail_strdup = fault == 2;
            fail_calloc_a_at = fault == 3 ? 2 : 0;
            fail_calloc = fault == 4;
            ret = usteer_config_apply(next.head, full, false);
            assert(ret == UBUS_STATUS_NO_MEMORY);
            assert(!fail_strdup && !fail_calloc);
            assert(config.aggressiveness == 0 && config.local_mode);
            assert(usteer_policy_config_generation == generation);
            assert(interfaces.avl.count == 1);
            assert(vlist_find(&interfaces, "lab-orig", iface, node) == iface);
            assert(config.ssid_list == ssid && config.aggressiveness_mac_list == mac);
            assert_script("/bin/true");
            assert(socket_calls == sockets && !remote_timer.pending && remote_fd.fd == -1);
            fail_memdup_at = fail_calloc_a_at = 0;
            assert(!usteer_config_apply(next.head, full, false));
            assert(config.aggressiveness == 2 && config.local_mode);
            assert(interfaces.avl.count == 2);
            assert(vlist_find(&interfaces, "lab-next0", iface, node));
            assert(vlist_find(&interfaces, "lab-next1", iface, node));
            assert(config.ssid_list && config.aggressiveness_mac_list);
            assert_script("/bin/false");
        }
    }
    config_commit_node_up_script(NULL);
    usteer_init_defaults();
    vlist_update(&interfaces);
    vlist_flush(&interfaces);
    blob_buf_free(&initial);
    blob_buf_free(&next);
    puts("PASS: A6 full/partial OOM rejects all staged lists, script and late interface allocation");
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
    test_wire_bounds();
    test_sender_roundtrip();
    test_legacy_packet();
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
    puts("PASS: remote A04 OOM staging, host allocation, partial channel and recovery");
    test_local_mode_transition();
    test_config_interface_oom();
    test_config_resource_oom();
    uloop_done();
    return 0;
}
