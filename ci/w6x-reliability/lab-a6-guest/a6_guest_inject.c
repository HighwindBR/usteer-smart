/* Test-only allocator instrumentation for isolated ARM64 OpenWrt guest.
 * Never ship this library with the router firmware. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <unistd.h>

struct blob_attr;
/* Counters are scoped to an explicit fault-arm token. Otherwise the next
 * test case could silently skip its intended allocation ordinal. */
static unsigned int seen_calloc_a, seen_calloc, seen_memdup, seen_strdup;
static char active_arm_token[64];

static void log_file(const char *file, const char *line)
{
    int fd = open(file, O_CREAT | O_WRONLY | O_APPEND, 0600);
    if (fd < 0)
        return;
    /* A short write is diagnostic-only, but do not silently ignore it. */
    ssize_t written = write(fd, line, strlen(line));
    (void)written;
    close(fd);
}

__attribute__((constructor)) static void loaded(void)
{
    char line[96];
    snprintf(line, sizeof(line), "A6_LOADED pid=%ld\n", (long)getpid());
    log_file("/tmp/a6-loader-trace", line);
}

static void trace_event(const char *name, unsigned int count, int failed)
{
    char line[128];
    snprintf(line, sizeof(line), "%s %u %s pid=%ld\n",
             name, count, failed ? "FAIL" : "PASS", (long)getpid());
    log_file("/tmp/a6-trace", line);
}

static int fault(const char *name, unsigned int *count)
{
    char spec[128] = {0}, target[64] = {0}, token[64] = {0};
    unsigned int ordinal = 0;
    int fd = open("/tmp/a6-arm", O_RDONLY);
    ssize_t n;

    if (fd < 0)
        return 0;
    n = read(fd, spec, sizeof(spec) - 1);
    close(fd);
    if (n <= 0 || sscanf(spec, "%63s %u %63s", target, &ordinal, token) != 3 ||
        !ordinal || strcmp(target, name))
        return 0;
    if (strcmp(active_arm_token, token)) {
        strcpy(active_arm_token, token);
        seen_calloc_a = seen_calloc = seen_memdup = seen_strdup = 0;
    }
    ++*count;
    if (*count == ordinal) {
        unlink("/tmp/a6-arm");
        trace_event(name, *count, 1);
        return 1;
    }
    trace_event(name, *count, 0);
    return 0;
}

struct blob_attr *blob_memdup(const struct blob_attr *attr)
{
    static struct blob_attr *(*real_fn)(const struct blob_attr *);
    if (fault("blob_memdup", &seen_memdup)) {
        Dl_info origin = {0};
        const char *module = "UNKNOWN";
        char line[256];
        if (dladdr(__builtin_return_address(0), &origin) && origin.dli_fname)
            module = origin.dli_fname;
        snprintf(line, sizeof(line), "A6_CALLER module=%s pid=%ld\n",
                 module, (long)getpid());
        log_file("/tmp/a6-trace", line);
        return NULL;
    }
    if (!real_fn)
        real_fn = dlsym(RTLD_NEXT, "blob_memdup");
    return real_fn ? real_fn(attr) : NULL;
}

/* The minimal guest preload intentionally avoids global libc overrides.
 * Host-only tests may enable extra hooks; a fixed-signature varargs
 * __calloc_a wrapper cannot transparently forward every possible call. */
#ifdef A6_TEST_ALL_ALLOCATORS
/* Only the known usteer one-part calloc_a call shape is supported in this
 * disposable instrumentation. Do not use as general libubox replacement. */
void *__calloc_a(size_t length, void **part, size_t part_length, void *end)
{
    static void *(*real_fn)(size_t, void **, size_t, void *);
    if (fault("calloc_a", &seen_calloc_a))
        return NULL;
    if (!real_fn)
        real_fn = dlsym(RTLD_NEXT, "__calloc_a");
    return real_fn ? real_fn(length, part, part_length, end) : NULL;
}

void *calloc(size_t count, size_t size)
{
    void *p;
    if (fault("calloc", &seen_calloc))
        return NULL;
    if (count && size > SIZE_MAX / count)
        return NULL;
    p = malloc(count * size);
    if (p)
        memset(p, 0, count * size);
    return p;
}

char *strdup(const char *text)
{
    size_t size;
    char *p;
    if (fault("strdup", &seen_strdup))
        return NULL;
    size = strlen(text) + 1;
    p = malloc(size);
    if (p)
        memcpy(p, text, size);
    return p;
}

#endif /* A6_TEST_ALL_ALLOCATORS */
