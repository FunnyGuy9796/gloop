#include <stdint.h>
#include <stddef.h>
#include <limine.h>
#include "smp.h"
#include "tlb.h"
#include "threads.h"
#include "../memory/gdt.h"
#include "../memory/ist.h"
#include "../memory/paging.h"
#include "../input/lapic.h"
#include "../userspace/userspace.h"
#include "../responses.h"
#include "../misc.h"

#define MAX_CPUS 64
#define SMP_SCHEDULE 1

static struct cpu cpus[MAX_CPUS];
static struct thread idle_threads[MAX_CPUS];
static struct kstack idle_stacks[MAX_CPUS];
static uint64_t bsp_cr0, bsp_cr4;
static uint32_t online = 1;

static __attribute__((noreturn)) void ap_main(struct cpu *cpu) {
    __asm__ volatile ("mov %0, %%cr4" :: "r"(bsp_cr4));
    __asm__ volatile ("mov %0, %%cr0" :: "r"(bsp_cr0));

    gdt_init_cpu(cpu);
    idt_init();
    tss_set_kernel_stack(cpu->kernel_rsp);
    ist_init_cpu();
    
    if (lapic_init_cpu() != 0)
        panic("failed to initialize AP's local APIC");
    
    syscall_init();
    scheduler_init_ap(&idle_threads[cpu->id], &idle_stacks[cpu->id]);

    __atomic_add_fetch(&online, 1, __ATOMIC_SEQ_CST);

#if SMP_SCHEDULE
    lapic_timer_start(0x20, TIMER_HZ);
    tlb_cpu_ready();

    __asm__ volatile ("sti");
#endif

    for (;;)
        __asm__ volatile ("hlt");
}

static void ap_entry(struct limine_mp_info *info) {
    struct cpu *cpu = (struct cpu *)info->extra_argument;

    __asm__ volatile (
        "mov %0, %%cr3\n"
        "mov %1, %%rsp\n"
        "xor %%ebp, %%ebp\n"
        "call *%2\n"
        :: "r"(kernel_pml4_phys), "r"(cpu->kernel_rsp), "r"(ap_main), "D"(cpu)
        : "memory"
    );

    __builtin_unreachable();
}

void smp_init() {
    struct limine_mp_response *mp = responses.mp;
    uint32_t id = 1;

    __asm__ volatile ("mov %%cr0, %0" : "=r"(bsp_cr0));
    __asm__ volatile ("mov %%cr4, %0" : "=r"(bsp_cr4));

    for (uint64_t i = 0; i < mp->cpu_count && id < MAX_CPUS; i++) {
        struct limine_mp_info *info = mp->cpus[i];

        if (info->lapic_id == mp->bsp_lapic_id)
            continue;

        if (kstack_alloc(&idle_stacks[id], 0) != 0)
            panic("no stack for AP");

        cpus[id].id = id;
        cpus[id].lapic_id = info->lapic_id;
        cpus[id].kernel_rsp = idle_stacks[id].top;

        info->extra_argument = (uint64_t)&cpus[id];

        __atomic_store_n(&info->goto_address, ap_entry, __ATOMIC_SEQ_CST);

        id++;

        while (__atomic_load_n(&online, __ATOMIC_ACQUIRE) < id)
            __asm__ volatile ("pause");
    }
}