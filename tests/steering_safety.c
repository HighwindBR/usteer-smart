/* SPDX-License-Identifier: GPL-2.0-only */
#include "../steering_safety.h"
#include <assert.h>
#include <stdio.h>
int main(void)
{
	assert(!usteer_signal_margin(-61, -65, 5));
	assert(usteer_signal_margin(-60, -65, 5));
	assert(!usteer_signal_margin(-70, -60, 5));
	assert(!usteer_signal_margin(INT32_MIN, INT32_MAX, UINT32_MAX));
	assert(usteer_elapsed(10, 20) == 0);
	assert(usteer_deadline(UINT64_MAX - 1, 100) == UINT64_MAX);
	assert(usteer_btm_timer(1000, 900, 100) == 0);
	assert(usteer_btm_timer(0, UINT64_MAX, 1) == UINT16_MAX);
	assert(usteer_btm_validity(100) == 100);
	assert(usteer_btm_validity(1) == 255);
	assert(usteer_btm_validity(20000) == 1);
	assert(usteer_btm_validity(0) == 100);
	assert(!usteer_btm_cooldown(1000, 0, 300000));
	assert(usteer_btm_cooldown(1000, 900, 300000));
	assert(!usteer_btm_cooldown(300900, 900, 300000));
	puts("PASS: steering arithmetic and timer boundaries");
	return 0;
}
