#include "time.h"
#include "input/lapic.h"
#include "devices/rtc.h"
#include "devices/tsc.h"
#include "output/serial.h"
#include "misc.h"

#define NS_PER_SEC 1000000000LL

static int64_t boot_epoch_ns;

void time_init() {
    tsc_init();

    boot_epoch_ns = rtc_to_unix(rtc_now()) * NS_PER_SEC;
}

int64_t time_get_ns(int clock_id) {
    int64_t mono = tsc_ns();

    switch (clock_id) {
        case CLOCK_MONOTONIC:
            return mono;
        
        case CLOCK_REALTIME:
            return boot_epoch_ns + mono;
        
        default:
            return -1;
    }
}