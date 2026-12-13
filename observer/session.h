/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_OBSERVER_SESSION_H
#define USTEER_OBSERVER_SESSION_H
#include <stdbool.h>
#include <stdint.h>

/* Internal opaque process identity, not a secret, RF identity or credential.
 * No fallback, no blocking wait for entropy, no partial output on failure. */
bool obs_session_generate(uint64_t *session);
#endif
