#include <stdint.h>
#include <stdbool.h>
#include <cpuid.h>
#include "tsc.h"
#include "../misc.h"
#include "../output/serial.h"

static uint64_t tsc_base, mult;

static inline uint64_t rdtsc() {
    uint32_t lo, hi;

    __asm__ volatile("lfence; rdtsc" : "=a"(lo), "=d"(hi));

    return ((uint64_t)hi << 32) | lo;
}

static bool tsc_invariant() {
    unsigned a, b, c, d;

    return __get_cpuid(0x80000007, &a, &b, &c, &d) && (d & (1 << 8));
}

static uint64_t tsc_calibrate() {
    const uint16_t count = 11932;

    outb(0x61, (inb(0x61) & ~0x02) | 0x01);
    outb(0x43, 0xB0);
    outb(0x42, count & 0xFF);
    outb(0x42, count >> 8);

    uint64_t start = rdtsc();

    while (!(inb(0x61) & 0x20));

    uint64_t end = rdtsc();

    return (end - start) * 1193182 / count;
}

void tsc_init() {
    if (!tsc_invariant())
        serial_write("[W] tsc.c: tsc invariant - the rate may not be constant on this CPU\n");
    
    mult = (1000000000ULL << 32) / tsc_calibrate();
    tsc_base = rdtsc();
}

uint64_t tsc_ns() {
    return ((unsigned __int128)(rdtsc() - tsc_base) * mult) >> 32;
}