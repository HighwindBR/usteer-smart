/* Preparation-only clock reader. No file access or mutation. */
#define _GNU_SOURCE
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>

int main(int argc, char **argv)
{
    struct timespec ts;
    uint64_t cs;
    (void)argv;
    if (argc != 1)
        return 2;
    if (clock_gettime(CLOCK_BOOTTIME, &ts) != 0 ||
        ts.tv_sec < 0 || ts.tv_sec > 999999999 ||
        ts.tv_nsec < 0 || ts.tv_nsec >= 1000000000L) {
        fputs("CLOCK_UNAVAILABLE\n", stderr);
        return 1;
    }
    cs = (uint64_t)ts.tv_sec * 100 + (uint64_t)ts.tv_nsec / 10000000;
    if (printf("%" PRIu64 "\n", cs) < 0 || fflush(stdout) != 0)
        return 1;
    return 0;
}
