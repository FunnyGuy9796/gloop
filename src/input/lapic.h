#ifndef LAPIC_H
#define LAPIC_H

#define LAPIC_ID 0x020
#define LAPIC_TPR 0x080
#define LAPIC_EOI 0x0b0
#define LAPIC_SVR 0x0f0
#define LAPIC_LINT0 0x350
#define LAPIC_LINT1 0x360
#define LAPIC_SPURIOUS_VECTOR 0xff

#define LAPIC_LVT_THERMAL 0x330
#define LAPIC_LVT_PERFMON 0x340
#define LAPIC_LVT_ERROR 0x370

#define LAPIC_LVT_TIMER  0x320
#define LAPIC_TIMER_INIT 0x380
#define LAPIC_TIMER_CUR  0x390
#define LAPIC_TIMER_DIV  0x3e0

#define TIMER_HZ 1000

#define IOAPIC_DEFAULT_PHYS 0xfec00000

static inline uint64_t rdmsr(uint32_t msr) {
    uint32_t lo, hi;

    __asm__ volatile ("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));

    return ((uint64_t)hi << 32) | lo;
}

static inline void wrmsr(uint32_t msr, uint64_t value) {
    uint32_t lo = (uint32_t)value;
    uint32_t hi = (uint32_t)(value >> 32);

    __asm__ volatile ("wrmsr" : : "a"(lo), "d"(hi), "c"(msr) : "memory");
}

void lapic_write(uint32_t reg, uint32_t v);
uint32_t lapic_read(uint32_t reg);
int lapic_init();
void lapic_stop_others();
void lapic_eoi();
void lapic_timer_calibrate();
void lapic_timer_start(uint8_t vector, uint32_t hz);
void ioapic_init(uint64_t phys);
void ioapic_route(uint32_t pin, uint8_t vector, uint8_t apic_id);
void lapic_send_ipi(uint8_t apic_id, uint8_t vector);

#endif