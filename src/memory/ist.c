#include "ist.h"
#include "gdt.h"
#include "../output/serial.h"
#include "../multi/kstack.h"
#include "../input/idt.h"

void ist_init() {
    struct kstack nmi_stack, mc_stack;

    if (kstack_alloc(&nmi_stack, 0) != 0 || kstack_alloc(&mc_stack, 0) != 0) {
        serial_write("[E] memory/ist.c: ist_init() -> failed to allocate IST stacks\n");

        for (;;)
            __asm__ volatile ("cli; hlt");
    }

    tss_set_ist(IST_NMI, nmi_stack.top);
    tss_set_ist(IST_MC, mc_stack.top);

    idt_set_ist(2, IST_NMI);
    idt_set_ist(18, IST_MC);
}