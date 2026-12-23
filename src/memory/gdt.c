#include <stdint.h>
#include "gdt.h"
#include "ist.h"
#include "../multi/kstack.h"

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

struct gdt_ptr {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

static uint64_t gdt[7];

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

static struct tss tss;
static uint8_t df_stack[16384] __attribute__((aligned(16)));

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

static void gdt_set_tss(int idx, uint64_t base, uint32_t limit) {
    gdt[idx] = (limit & 0xffff) | ((base & 0xffffff) << 16) | ((uint64_t)0x89 << 40) | ((uint64_t)((limit >> 16) & 0xf) << 48) | ((base & 0xff000000) << 32);
    gdt[idx + 1] = base >> 32;
}

void gdt_init() {
    gdt[0] = 0;
    gdt[1] = gdt_descriptor(0, 0xfffff, (GDT_CODE_PL0));
    gdt[2] = gdt_descriptor(0, 0xfffff, (GDT_DATA_PL0));
    gdt[3] = gdt_descriptor(0, 0xfffff, (GDT_DATA_PL3));
    gdt[4] = gdt_descriptor(0, 0xfffff, (GDT_CODE_PL3));

    tss.iopb_offset = sizeof(tss);

    struct kstack df_stack;

    kstack_alloc(&df_stack, 0);
    tss_set_ist(IST_DF, df_stack.top);

    gdt_set_tss(5, (uint64_t)&tss, sizeof(tss) - 1);

    struct gdt_ptr gdtr = { sizeof(gdt) - 1, (uint64_t)gdt };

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
}

void tss_set_kernel_stack(uint64_t stack_top) {
    tss.rsp0 = stack_top;
}

void tss_set_ist(int ist, uint64_t stack_top) {
    if (ist < 1 || ist > 7)
        return;
    
    tss.ist[ist - 1] = stack_top;
}