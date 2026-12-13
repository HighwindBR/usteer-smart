/* SPDX-License-Identifier: GPL-2.0-only */
/* Linked into a disposable main executable, never the normal lab target. */
#include "../usteer.h"
#include <assert.h>
#include <errno.h>
#include <sys/random.h>
ssize_t __wrap_getrandom(void *buf, size_t len, unsigned int flags)
{
    (void)buf;
    (void)len;
    assert(flags == GRND_NONBLOCK);
    if (getenv("TEST_NO_ENTROPY_CALL"))
        abort();
    errno = EAGAIN;
    return -1;
}
struct ubus_context *__wrap_ubus_connect(const char *path)
{
    (void)path;
    abort(); /* every invocation in this negative fixture must fail pre-connect */
}
