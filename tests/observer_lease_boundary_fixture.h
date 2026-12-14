/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_TEST_OBSERVER_LEASE_BOUNDARY_FIXTURE_H
#define USTEER_TEST_OBSERVER_LEASE_BOUNDARY_FIXTURE_H
#include "../observer/daemon_lifetime.h"
/* Test executable only: qualified independent synthetic replay.
 * Real callback events can destroy this state, never grant authority. */
void obs_test_lease_seed(void);
void obs_test_lease_assert_live(void);
void obs_test_lease_check(enum obs_daemon_boundary_kind first_kind,uint64_t ap,
    bool terminal,bool finish);
void obs_fixture_lease_boundary(enum obs_daemon_boundary_kind kind,uint64_t ap);
#endif
