#include "ist.h"
#include "gdt.h"
#include "../output/serial.h"
#include "../multi/kstack.h"
#include "../input/idt.h"

static void ist_alloc(int ist) {
    struct kstack stack;
 
    if (kstack_alloc(&stack, 0) != 0) {
        serial_write("[E] ist.c: ist_alloc() -> failed to allocate IST stack\n");
 
        for (;;)
            __asm__ volatile ("cli; hlt");
    }
 
    tss_set_ist(ist, stack.top);
}

void ist_init() {
    ist_alloc(IST_NMI);
    ist_alloc(IST_MC);
 
    idt_set_ist(2, IST_NMI);
    idt_set_ist(18, IST_MC);
}
 
void ist_init_cpu() {
    ist_alloc(IST_DF);
    ist_alloc(IST_NMI);
    ist_alloc(IST_MC);
}