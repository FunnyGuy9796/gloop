#include <stdint.h>
#include "tlb.h"
#include "../memory/gdt.h"
#include "../input/idt.h"
#include "spinlock.h"

#define TLB_VECTOR 0xfd

static spinlock_t tlb_lock;
static uint64_t ready, pending;
static uint8_t apic_ids[64];

static void flush() {
    uint64_t cr3;

    __asm__ volatile ("mov %%cr3, %0; mov %0, %%cr3" : "=r"(cr3) :: "memory");
}

static void service() {
    uint64_t me = 1ULL << this_cpu()->id;

    if (__atomic_load_n(&pending, __ATOMIC_ACQUIRE) & me) {
        flush();

        __atomic_and_fetch(&pending, ~me, __ATOMIC_RELEASE);
    }
}

static void tlb_ipi(struct interrupt_frame *f) {
    (void)f;
    
    service();
}

void tlb_init() {
    irq_register(TLB_VECTOR, tlb_ipi);
}

void tlb_cpu_ready() {
    apic_ids[this_cpu()->id] = this_cpu()->lapic_id;

    __atomic_or_fetch(&ready, 1ULL << this_cpu()->id, __ATOMIC_RELEASE);
}

void tlb_shootdown() {
    uint64_t irq = irq_save();

    while (__atomic_exchange_n(&tlb_lock.locked, 1, __ATOMIC_ACQUIRE))
        service();

    flush();

    uint64_t targets = __atomic_load_n(&ready, __ATOMIC_ACQUIRE) & ~(1ULL << this_cpu()->id);
    
    __atomic_store_n(&pending, targets, __ATOMIC_RELEASE);

    for (int i = 0; i < 64; i++)
        if (targets & (1ULL << i))
            lapic_send_ipi(apic_ids[i], TLB_VECTOR);

    while (__atomic_load_n(&pending, __ATOMIC_ACQUIRE))
        __asm__ volatile ("pause");

    spin_unlock(&tlb_lock);
    irq_restore(irq);
}