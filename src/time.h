#ifndef TIME_H
#define TIME_H

#include <stdint.h>

enum clock_id { CLOCK_REALTIME, CLOCK_MONOTONIC, CLOCK_PROCESS_CPUTIME };

void time_init();
int64_t time_get_ns(int clock_id);

#endif