#ifndef GDT_H
#define GDT_H

#include <stdint.h>

struct tss {
    uint32_t reserved0;
    uint64_t rsp0;
    uint64_t rsp1;
    uint64_t rsp2;
    uint64_t reserved1;
    uint64_t ist[7];
    uint64_t reserved2;
    uint16_t reserved3;
    uint16_t iopb_offset;
} __attribute__((packed));

struct cpu {
    struct cpu *self;
    uint64_t kernel_rsp;
    uint64_t user_rsp;
    uint32_t id;
    uint32_t lapic_id;
    uint64_t gdt[7];
    struct tss tss;
    struct thread *curr_thread;
    struct thread *idle_thread;
} __attribute__((aligned(64))); 

static inline struct cpu *this_cpu() {
    struct cpu *cpu;

    __asm__ volatile ("movq %%gs:0, %0" : "=r"(cpu));

    return cpu;
}

void cpu_set_current(struct cpu *cpu);
void gdt_init_cpu(struct cpu *cpu);
void gdt_init();
void tss_set_kernel_stack(uint64_t stack_top);
void tss_set_ist(int ist, uint64_t stack_top);

#endif