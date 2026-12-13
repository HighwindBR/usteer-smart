/* SPDX-License-Identifier: GPL-2.0-only */
#include "session.h"
#include <errno.h>
#include <stddef.h>
#include <sys/random.h>

bool obs_session_generate(uint64_t *session)
{
    uint64_t value = 0;
    size_t filled = 0;
    if (!session)
        return false;
    *session = 0;
    /* Bounded retries even with repeated short reads or interruptions. */
    for (unsigned int i = 0; i < 8 && filled < sizeof(value); ++i) {
        size_t left = sizeof(value) - filled;
        ssize_t n = getrandom((unsigned char *)&value + filled, left, GRND_NONBLOCK);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0 || (size_t)n > left)
            return false;
        filled += (size_t)n;
    }
    if (filled != sizeof(value) || !value)
        return false;
    *session = value;
    return true;
}
