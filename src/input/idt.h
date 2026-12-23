#ifndef IDT_H
#define IDT_H

struct interrupt_frame {
    uint64_t r15, r14, r13, r12, r11, r10, r9, r8;
    uint64_t rdi, rsi, rbp, rbx, rdx, rcx, rax;
    uint64_t vector, error_code;
    uint64_t rip, cs, rflags, rsp, ss;
};

typedef void (*irq_handler_t)(struct interrupt_frame *);

void idt_init();
void idt_set_ist(int vec, uint8_t ist);
void irq_register(uint8_t vec, irq_handler_t h);

static inline uint64_t irq_save(void) {
    uint64_t flags;
    __asm__ volatile (
        "pushfq\n\t"
        "cli\n\t"
        "popq %0"
        : "=r"(flags)
        :
        : "memory"
    );
    return flags;
}

static inline void irq_restore(uint64_t flags) {
    __asm__ volatile (
        "pushq %0\n\t"
        "popfq"
        :
        : "r"(flags)
        : "memory", "cc"
    );
}

#endif