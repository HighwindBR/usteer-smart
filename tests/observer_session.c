/* SPDX-License-Identifier: GPL-2.0-only */
#include "../observer/session.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/random.h>

enum mode { REAL, INTERRUPT_SHORT, NO_ENTROPY, ZERO_READ, ZERO_VALUE,
    ALL_INTERRUPTS, ALL_SHORT, OVERSIZED, UNAVAILABLE };
static enum mode mode;
static unsigned int calls;
ssize_t __real_getrandom(void *buf, size_t len, unsigned int flags);
ssize_t __wrap_getrandom(void *buf, size_t len, unsigned int flags)
{
    assert(flags == GRND_NONBLOCK);
    ++calls;
    switch (mode) {
    case REAL: return __real_getrandom(buf, len, flags);
    case INTERRUPT_SHORT:
        if (calls == 1) { errno = EINTR; return -1; }
        if (calls == 2) { memset(buf, 1, 3); return 3; }
        memset(buf, 2, len); return len;
    case NO_ENTROPY: errno = EAGAIN; return -1;
    case ZERO_READ: return 0;
    case ZERO_VALUE: memset(buf, 0, len); return len;
    case ALL_INTERRUPTS: errno = EINTR; return -1;
    case ALL_SHORT:
        if (calls == 1) { errno = EINTR; return -1; }
        memset(buf, 1, 1); return 1;
    case OVERSIZED: return len + 1;
    case UNAVAILABLE: errno = ENOSYS; return -1;
    }
    return -1;
}
static void reject(enum mode m, unsigned int expected_calls)
{
    uint64_t session = UINT64_MAX;
    mode = m; calls = 0;
    assert(!obs_session_generate(&session));
    assert(!session && calls == expected_calls);
}
int main(void)
{
    uint64_t session = 0, values[64];
    assert(!obs_session_generate(NULL) && !calls);
    mode = INTERRUPT_SHORT;
    assert(obs_session_generate(&session) && session && calls == 3);
    puts("PASS entropy partial reads and EINTR, exact bounded fill");
    reject(NO_ENTROPY, 1);
    reject(ZERO_READ, 1);
    reject(ZERO_VALUE, 1);
    reject(ALL_INTERRUPTS, 8);
    reject(ALL_SHORT, 8);
    reject(OVERSIZED, 1);
    reject(UNAVAILABLE, 1);
    puts("PASS entropy failures clear output, no fallback or unbounded retry");
    mode = REAL;
    for (unsigned int i = 0; i < 64; ++i) {
        assert(obs_session_generate(&values[i]) && values[i]);
        for (unsigned int j = 0; j < i; ++j)
            assert(values[i] != values[j]);
    }
    puts("PASS 64 real kernel entropy sessions nonzero and distinct in sample");
    return 0;
}
