#include <stdint.h>
#include <stddef.h>
#include "lapic.h"
#include "../misc.h"
#include "../memory/paging.h"
#include "../responses.h"

#define MSR_APIC_BASE 0x1b

static volatile uint32_t *lapic = NULL;
static uint32_t ticks_per_ms;
static volatile uint32_t *ioapic = NULL;

void lapic_write(uint32_t reg, uint32_t v) {
    lapic[reg / 4] = v;
}

uint32_t lapic_read(uint32_t reg) {
    return lapic[reg / 4];
}

int lapic_init_cpu() {
    uint64_t base = rdmsr(MSR_APIC_BASE);

    if (base & (1ULL << 10))
        return 1;

    wrmsr(MSR_APIC_BASE, base | (1ULL << 11));

    lapic_write(LAPIC_TPR, 0);
    lapic_write(LAPIC_LINT0, 1 << 16);
    lapic_write(LAPIC_LINT1, 0x400);
    lapic_write(LAPIC_SVR, (1 << 8) | LAPIC_SPURIOUS_VECTOR);

    lapic_write(LAPIC_LVT_TIMER, 1 << 16);
    lapic_write(LAPIC_LVT_THERMAL, 1 << 16);
    lapic_write(LAPIC_LVT_PERFMON, 1 << 16);
    lapic_write(LAPIC_LVT_ERROR, 1 << 16);

    return 0;
}

int lapic_init() {
    uint64_t phys = rdmsr(MSR_APIC_BASE) & PTE_ADDR;
    uint64_t virt = phys + responses.hhdm->offset;

    paging_map_page(kernel_pml4, virt, phys, PTE_WRITE | PTE_NX | PTE_PCD | PTE_PWT);

    lapic = (volatile uint32_t *)virt;

    return lapic_init_cpu();
}

void lapic_stop_others() {
    if (lapic)
        lapic_write(0x300, 0xc4400);
}

void lapic_eoi() {
    lapic_write(LAPIC_EOI, 0);
}

void lapic_timer_calibrate() {
    lapic_write(LAPIC_TIMER_DIV, 0x3);
    lapic_write(LAPIC_LVT_TIMER, 1 << 16);

    outb(0x61, inb(0x61) & ~0x03);
    outb(0x43, 0xb0);
    outb(0x42, 11932 & 0xff);
    outb(0x42, 11932 >> 8);

    outb(0x61, (inb(0x61) & ~0x02) | 0x01);
    lapic_write(LAPIC_TIMER_INIT, 0xffffffff);

    while (!(inb(0x61) & 0x20));

    uint32_t elapsed = 0xffffffff - lapic_read(LAPIC_TIMER_CUR);

    lapic_write(LAPIC_TIMER_INIT, 0);

    ticks_per_ms = elapsed / 10;
}

void lapic_timer_start(uint8_t vector, uint32_t hz) {
    lapic_write(LAPIC_TIMER_DIV, 0x3);
    lapic_write(LAPIC_LVT_TIMER, (1 << 17) | vector);
    lapic_write(LAPIC_TIMER_INIT, ticks_per_ms * 1000 / hz);
}

void ioapic_init(uint64_t phys) {
    uint64_t virt = phys + responses.hhdm->offset;

    paging_map_page(kernel_pml4, virt, phys, PTE_WRITE | PTE_NX | PTE_PCD | PTE_PWT);

    ioapic = (volatile uint32_t *)virt;
}

static void ioapic_write(uint8_t reg, uint32_t val) {
    ioapic[0] = reg;
    ioapic[4] = val;
}

void ioapic_route(uint32_t pin, uint8_t vector, uint8_t apic_id) {
    ioapic_write(0x11 + 2 * pin, (uint32_t)apic_id << 24);
    ioapic_write(0x10 + 2 * pin, vector);
}

void lapic_send_ipi(uint8_t apic_id, uint8_t vector) {
    while (lapic_read(0x300) & (1 << 12))
        __asm__ volatile ("pause");

    lapic_write(0x310, (uint32_t)apic_id << 24);
    lapic_write(0x300, vector);
}