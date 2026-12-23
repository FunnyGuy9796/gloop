#ifndef SERIAL_H
#define SERIAL_H

#include <stdint.h>

#define COM1 0x3f8

int serial_init();
void serial_put(char a);
void serial_write(const char *str);
void serial_hex(const char *label, uint64_t hex);

#endif