#ifndef KHEAP_H
#define KHEAP_H

#include <stdint.h>

extern uint64_t kheap_size;
extern uint64_t kheap_count;

int kheap_init();
void *kmalloc(size_t size);
void kfree(void *addr);

#endif