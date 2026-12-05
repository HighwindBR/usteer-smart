/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef USTEER_STEERING_SAFETY_H
#define USTEER_STEERING_SAFETY_H
#include <stdbool.h>
#include <stdint.h>
static inline uint64_t usteer_elapsed(uint64_t now, uint64_t then)
{
	return now >= then ? now - then : 0;
}
static inline uint64_t usteer_deadline(uint64_t now, uint32_t delay)
{
	return UINT64_MAX - now < delay ? UINT64_MAX : now + delay;
}
static inline uint32_t usteer_beacon_count(uint64_t ms, int interval, uint32_t cap)
{
	uint64_t n = ms / (interval > 0 ? (unsigned int)interval : 100);
	return n > cap ? cap : (uint32_t)n;
}
static inline uint8_t usteer_btm_validity(int interval)
{
	uint32_t n = usteer_beacon_count(10000, interval, UINT8_MAX);
	return n ? n : 1;
}
static inline uint32_t usteer_btm_timer(uint64_t now, uint64_t end, int interval)
{
	return usteer_beacon_count(usteer_elapsed(end, now), interval, UINT16_MAX);
}
static inline bool usteer_signal_margin(int signal, int reference, uint32_t margin)
{
	return (int64_t)signal - reference >= (int64_t)margin;
}
static inline bool usteer_btm_cooldown(uint64_t now, uint64_t response, uint32_t delay)
{
	return response && usteer_elapsed(now, response) < delay;
}
#endif
