/* SPDX-License-Identifier: GPL-2.0-only */
#include "../config_safety.h"
#include <assert.h>
#include <stdio.h>
int main(void)
{
	uint8_t mac[6], expected[] = {0, 0x11, 0x22, 0xaa, 0xbb, 0xff};
	uint32_t level;
	char valid[] = "00:11:22:aA:bB:ff,0";
	const char *invalid[] = {NULL, "", "00:11:22:aa:bb:ff", "00:11:22:aa:bb:ff,5",
		"00:11:22:aa:bb:ff,x", "00:11:22:aa:bb:ff:1", "gg:11:22:aa:bb:ff,1",
		"00-11:22:aa:bb:ff,1", "00:11:22:aa:bb:ff,10",
		"00:11:22:aa:bb:ff,1AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"};
	for (unsigned i = 0; i <= 4; i++) {
		valid[18] = '0' + i;
		assert(usteer_parse_aggressiveness(valid, mac, &level));
		assert(level == i && !memcmp(mac, expected, sizeof(mac)));
		assert(usteer_config_aggressiveness_valid(i));
	}
	for (unsigned i = 0; i < sizeof(invalid)/sizeof(invalid[0]); i++)
		assert(!usteer_parse_aggressiveness(invalid[i], mac, &level));
	assert(!usteer_config_aggressiveness_valid(5));
	assert(!usteer_config_aggressiveness_valid(UINT32_MAX));
	assert(!usteer_config_update_interval_valid(0));
	assert(usteer_config_update_interval_valid(1));
	assert(usteer_config_update_interval_valid(1000));
	assert(usteer_config_update_interval_valid(INT32_MAX));
	assert(!usteer_config_update_interval_valid(UINT32_MAX));
	assert(usteer_config_beacon_interval_valid(0));
	assert(usteer_config_beacon_interval_valid(1));
	assert(usteer_config_beacon_interval_valid(INT32_MAX));
	assert(!usteer_config_beacon_interval_valid((uint32_t)INT32_MAX + 1));
	assert(!usteer_config_beacon_interval_valid(UINT32_MAX));
	puts("PASS: configuration parser and scalar bounds");
	return 0;
}
