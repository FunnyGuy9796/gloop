#include <stdint.h>
#include "idt.h"
#include "lapic.h"
#include "../output/serial.h"
#include "../multi/threads.h"
#include "../memory/gdt.h"
#include "../misc.h"

struct idt_entry {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t ist;
    uint8_t type_attr;
    uint16_t offset_mid;
    uint32_t offset_high;
    uint32_t zero;
} __attribute__((packed));

struct idt_ptr {
    uint16_t limit;
    uint64_t base;
} __attribute__((packed));

static struct idt_entry idt[256];
static irq_handler_t irq_handlers[256];
extern void *isr_stub_table[256];

static void idt_set_gate(int vec, void *handler, uint8_t ist) {
    uint64_t addr = (uint64_t)handler;

    idt[vec].offset_low = addr & 0xffff;
    idt[vec].selector = 0x08;
    idt[vec].ist = ist & 0x7;
    idt[vec].type_attr = 0x8e;
    idt[vec].offset_mid = (addr >> 16) & 0xffff;
    idt[vec].offset_high = addr >> 32;
    idt[vec].zero = 0;
}

void idt_init() {
    for (int i = 0; i < 256; i++)
        idt_set_gate(i, isr_stub_table[i], i == 8 ? 1 : 0);
    
    struct idt_ptr idtr = { sizeof(idt) - 1, (uint64_t)idt };

    __asm__ volatile ("lidt %0" :: "m"(idtr));

    outb(0x20, 0x11);
    outb(0xa0, 0x11);
    outb(0x21, 0x20);
    outb(0xa1, 0x28);
    outb(0x21, 0x04);
    outb(0xa1, 0x02);
    outb(0x21, 0x01);
    outb(0xa1, 0x01);
    outb(0x21, 0xff);
    outb(0xa1, 0xff);
}

void idt_set_ist(int vec, uint8_t ist) {
    idt[vec].ist = ist & 0x7;
}

static inline bool from_user(const struct interrupt_frame *f) {
    return (f->cs & 3) == 3;
}

static void backtrace(uint64_t rbp) {
    for (int i = 0; i < 16; i++) {
        if (rbp < 0xffff800000000000ULL || (rbp & 7))
            break;

        uint64_t *frame = (uint64_t *)rbp;
        uint64_t ret = frame[1];

        if (ret < 0xffffffff80000000ULL)
            break;

        serial_hex("  ret: ", ret);
        serial_write("\n");

        rbp = frame[0];
    }
}

static void dump(struct interrupt_frame *f) {
    uint64_t cr2 = 0;

    if (f->vector == 14)
        __asm__ volatile ("movq %%cr2, %0" : "=r"(cr2));

    serial_hex("vector: ", f->vector);
    serial_write("\n");

    serial_hex("error_code: ", f->error_code);
    serial_write("\n");

    if (f->vector == 14) {
        serial_hex("cr2: ", cr2);
        serial_write("\n");
    }

    serial_write("\n");
    serial_hex("rip: ", f->rip);
    serial_hex("  cs: ", f->cs);
    serial_hex("  rflags: ", f->rflags);
    serial_hex("  rsp: ", f->rsp);
    serial_hex("  ss: ", f->ss);
    serial_write("\n");
    serial_hex("  rax: ", f->rax);
    serial_hex("  rbx: ", f->rbx);
    serial_hex("  rcx: ", f->rcx);
    serial_hex("  rdx: ", f->rdx);
    serial_hex("  rbp: ", f->rbp);
    serial_hex("  rdi: ", f->rdi);
    serial_hex("  rsi: ", f->rsi);
    serial_write("\n");
    serial_hex("  r8: ", f->r8);
    serial_hex("  r9: ", f->r9);
    serial_hex("  r10: ", f->r10);
    serial_hex("  r11: ", f->r11);
    serial_hex("  r12: ", f->r12);
    serial_hex("  r13: ", f->r13);
    serial_hex("  r14: ", f->r14);
    serial_hex("  r15: ", f->r15);
    serial_write("\n\nbacktrace:\n");
    backtrace(f->rbp);
}

void exception_handler(struct interrupt_frame *f) {
    if (from_user(f)) {
        serial_write("[E] user fault...\n");
        dump(f);
        proc_kill(current_thread()->owner, -(int)f->vector);
    }

    panic_begin();
    dump(f);

    if (f->vector == 8)
        panic("double fault occurred");
    else
        panic("exception occurred");
}

void irq_register(uint8_t vec, irq_handler_t h) {
    irq_handlers[vec] = h;
}

void interrupt_handler(struct interrupt_frame *f) {
    if (f->vector == 2 && is_panic())
        for (;;)
            __asm__ volatile ("cli; hlt");

    if (f->vector < 32) {
        exception_handler(f);

        return;
    }

    if (f->vector == LAPIC_SPURIOUS_VECTOR)
        return;
    
    lapic_eoi();
    
    if (irq_handlers[f->vector])
        irq_handlers[f->vector](f);
    
    if (from_user(f))
        thread_check_kill();
}