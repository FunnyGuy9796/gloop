#include "gdt.h"
#include "ist.h"
#include "../input/lapic.h"
#include "../responses.h"

#define SEG_DESCTYPE(x) ((x) << 0x04)
#define SEG_PRES(x) ((x) << 0x07)
#define SEG_SAVL(x) ((x) << 0x0c)
#define SEG_LONG(x) ((x) << 0x0d)
#define SEG_SIZE(x) ((x) << 0x0e)
#define SEG_GRAN(x) ((x) << 0x0f)
#define SEG_PRIV(x) (((x) &  0x03) << 0x05)
 
#define SEG_DATA_RDWR 0x02
#define SEG_CODE_EXRD 0x0a
 
#define GDT_CODE_PL0 (SEG_DESCTYPE(1) | SEG_PRES(1) | SEG_SAVL(0) | SEG_LONG(1) | SEG_SIZE(0) | SEG_GRAN(1) | SEG_PRIV(0) | SEG_CODE_EXRD)
#define GDT_DATA_PL0 (SEG_DESCTYPE(1) | SEG_PRES(1) | SEG_SAVL(0) | SEG_LONG(0) | SEG_SIZE(1) | SEG_GRAN(1) | SEG_PRIV(0) | SEG_DATA_RDWR)
#define GDT_CODE_PL3 (SEG_DESCTYPE(1) | SEG_PRES(1) | SEG_SAVL(0) | SEG_LONG(1) | SEG_SIZE(0) | SEG_GRAN(1) | SEG_PRIV(3) | SEG_CODE_EXRD)
#define GDT_DATA_PL3 (SEG_DESCTYPE(1) | SEG_PRES(1) | SEG_SAVL(0) | SEG_LONG(0) | SEG_SIZE(1) | SEG_GRAN(1) | SEG_PRIV(3) | SEG_DATA_RDWR)

#define DF_STACK_SIZE 0x4000

#define MSR_GS_BASE 0xc0000101
#define MSR_KERNEL_GS_BASE 0xc0000102

struct gdt_ptr {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

static uint8_t df_stack[DF_STACK_SIZE] __attribute__((aligned(16)));
static struct cpu bsp_cpu;

static uint64_t gdt_descriptor(uint32_t base, uint32_t limit, uint16_t flag) {
    uint64_t desc;

    desc = limit & 0x000f0000;
    desc |= (flag << 8) & 0x00f0ff00;
    desc |= (base >> 16) & 0x000000ff;
    desc |= base & 0xff000000;

    desc <<= 32;

    desc |= (uint64_t)base << 16;
    desc |= limit & 0x0000ffff;
    
    return desc;
}

static void gdt_set_tss(uint64_t *gdt, uint64_t base, uint32_t limit) {
    gdt[5] = (limit & 0xffff) | ((base & 0xffffff) << 16) | ((uint64_t)0x89 << 40) | ((uint64_t)((limit >> 16) & 0xf) << 48) | ((base & 0xff000000) << 32);
    gdt[6] = base >> 32;
}

void cpu_set_current(struct cpu *cpu) {
    cpu->self = cpu;

    wrmsr(MSR_GS_BASE, (uint64_t)cpu);
    wrmsr(MSR_KERNEL_GS_BASE, 0);
}

void gdt_init_cpu(struct cpu *cpu) {
    cpu->gdt[0] = 0;
    cpu->gdt[1] = gdt_descriptor(0, 0xfffff, GDT_CODE_PL0);
    cpu->gdt[2] = gdt_descriptor(0, 0xfffff, GDT_DATA_PL0);
    cpu->gdt[3] = gdt_descriptor(0, 0xfffff, GDT_DATA_PL3);
    cpu->gdt[4] = gdt_descriptor(0, 0xfffff, GDT_CODE_PL3);

    cpu->tss.iopb_offset = sizeof(cpu->tss);

    gdt_set_tss(cpu->gdt, (uint64_t)&cpu->tss, sizeof(cpu->tss) - 1);

    struct gdt_ptr gdtr = { sizeof(cpu->gdt) - 1, (uint64_t)cpu->gdt };

    __asm__ volatile (
        "lgdt %0\n"
        "pushq $0x08\n"
        "leaq 1f(%%rip), %%rax\n"
        "pushq %%rax\n"
        "lretq\n"
        "1:\n"
        "movw $0x10, %%ax\n"
        "movw %%ax, %%ds\n"
        "movw %%ax, %%es\n"
        "movw %%ax, %%ss\n"
        "xorw %%ax, %%ax\n"
        "movw %%ax, %%fs\n"
        "movw %%ax, %%gs\n"
        "movw $0x28, %%ax\n"
        "ltr %%ax\n"
        : : "m"(gdtr) : "rax", "memory"
    );

    cpu_set_current(cpu);
}

void gdt_init() {
    bsp_cpu.id = 0;
    bsp_cpu.lapic_id = responses.mp->bsp_lapic_id;
    
    gdt_init_cpu(&bsp_cpu);
    tss_set_ist(IST_DF, (uint64_t)df_stack + DF_STACK_SIZE);
}

void tss_set_kernel_stack(uint64_t stack_top) {
    this_cpu()->tss.rsp0 = stack_top;
}

void tss_set_ist(int ist, uint64_t stack_top) {
    if (ist < 1 || ist > 7)
        return;
    
    this_cpu()->tss.ist[ist - 1] = stack_top;
}