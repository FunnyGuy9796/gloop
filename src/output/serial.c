#include "serial.h"
#include "../misc.h"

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
    while (*str)
        serial_put(*str++);
}

void serial_hex(const char *label, uint64_t hex) {
    char buf[17];

    itoa(hex, buf, sizeof(buf), 16);
    serial_write(label);
    serial_write("0x");
    serial_write(buf);
}