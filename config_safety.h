/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_CONFIG_SAFETY_H
#define USTEER_CONFIG_SAFETY_H
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
static inline int usteer_hex_digit(unsigned char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}
static inline bool usteer_parse_aggressiveness(const char *s, uint8_t mac[6], uint32_t *level)
{
	unsigned int i;
	if (!s || strlen(s) != 19 || s[17] != ',' || s[18] < '0' || s[18] > '4')
		return false;
	for (i = 0; i < 6; i++) {
		int hi = usteer_hex_digit(s[3*i]), lo = usteer_hex_digit(s[3*i+1]);
		if (hi < 0 || lo < 0 || (i < 5 && s[3*i+2] != ':'))
			return false;
		mac[i] = (uint8_t)((hi << 4) | lo);
	}
	*level = (uint32_t)(s[18] - '0');
	return true;
}
static inline bool usteer_config_aggressiveness_valid(uint32_t v) { return v <= 4; }
static inline bool usteer_config_update_interval_valid(uint32_t v) { return v > 0 && v <= INT32_MAX; }
static inline bool usteer_config_beacon_interval_valid(uint32_t v) { return v <= INT32_MAX; }
#endif
