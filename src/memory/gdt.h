#ifndef GDT_H
#define GDT_H

#include <stdint.h>

void gdt_init();
void tss_set_kernel_stack(uint64_t stack_top);
void tss_set_ist(int ist, uint64_t stack_top);

#endif