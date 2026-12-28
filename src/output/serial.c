#include "serial.h"
#include "../input/idt.h"
#include "../input/lapic.h"
#include "../multi/spinlock.h"
#include "../misc.h"

static spinlock_t lock;
static int cpu_panic = -1;

static int cpu_apic_id() {
    uint32_t a = 1, b, c = 0, d;

    __asm__ volatile ("cpuid" : "+a"(a), "=b"(b), "+c"(c), "=d"(d));

    return b >> 24;
}

void panic_begin() {
    __asm__ volatile ("cli");

    int me = cpu_apic_id(), expected = -1;

    if (__atomic_compare_exchange_n(&cpu_panic, &expected, me, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) {
        lapic_stop_others();
    } else if (expected != me) {
        for (;;)
            __asm__ volatile ("hlt");
    }
}

bool is_panic() {
    return cpu_panic != -1;
}

int serial_init() {
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x80);
    outb(COM1, 0x03);
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x03);
    outb(COM1 + 2, 0xc7);
    outb(COM1 + 4, 0x0b);
    outb(COM1 + 4, 0x1e);
    outb(COM1, 0xae);

    if (inb(COM1) != 0xae)
        return 1;

    outb(COM1 + 4, 0x0f);

    return 0;
}

void serial_put(char a) {
    while ((inb(COM1 + 5) & 0x20) == 0);

    outb(COM1, a);
}

void serial_write(const char *str) {
    if (__atomic_load_n(&cpu_panic, __ATOMIC_ACQUIRE) != -1) {
        while (*str)
            serial_put(*str++);

        return;
    }

    uint64_t irq = irq_save();

    spin_lock(&lock);

    while (*str)
        serial_put(*str++);

    spin_unlock(&lock);
    irq_restore(irq);
}

void serial_hex(const char *label, uint64_t hex) {
    char buf[17];

    itoa(hex, buf, sizeof(buf), 16);
    serial_write(label);
    serial_write("0x");
    serial_write(buf);
}