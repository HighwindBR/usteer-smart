/* Host-only synthetic exported dynamic symbols. Not firmware or OpenWrt. */
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
struct blob_attr { uint32_t value; };
struct blob_attr *blob_memdup(const struct blob_attr *src)
{
    struct blob_attr *out = malloc(sizeof(*out));
    if (out)
        memcpy(out, src, sizeof(*out));
    return out;
}
void *__calloc_a(size_t len, void **extra, size_t extra_len, void *end)
{
    char *obj;
    (void)end;
    obj = calloc(1, len + extra_len);
    if (obj && extra)
        *extra = obj + len;
    return obj;
}
