#include <stdbool.h>
#include <stddef.h>
#include "kheap.h"
#include "../input/idt.h"
#include "../multi/spinlock.h"
#include "paging.h"
#include "vmm.h"
#include "../output/serial.h"

#define KHEAP_BASE 0xffffd00000000000ULL
#define KHEAP_MAX (64ULL * 1024 * 1024)
#define KHEAP_ALIGN 16
#define ALIGN_UP(x, a) (((x) + (a) - 1) & ~((uint64_t)(a) - 1))

struct kblock {
    struct kblock *prev;
    struct kblock *next;
    size_t size;
    bool free;
} __attribute__((aligned(KHEAP_ALIGN)));

uint64_t kheap_size;
uint64_t kheap_count;

static struct kblock *head, *tail;
static spinlock_t lock;

static int grow(size_t size) {
    size_t need = (tail && tail->free) ? size - tail->size : size + sizeof(struct kblock);
    size_t bytes = ALIGN_UP(need, PAGE_SIZE);

    if (bytes > KHEAP_MAX - kheap_size)
        return -1;
    
    uintptr_t old_end = KHEAP_BASE + kheap_size;
    size_t mapped = 0;

    while (mapped < bytes) {
        if (vmm_map(kernel_pml4, old_end + mapped, PTE_WRITE | PTE_NX, FRAME_KERNEL, 0) != 0) {
            while (mapped) {
                mapped -= PAGE_SIZE;
                
                vmm_unmap(kernel_pml4, old_end + mapped);
            }
            
            return -1;
        }

        mapped += PAGE_SIZE;
    }

    if (mapped == 0)
        return -1;
    
    kheap_size += mapped;
    kheap_count += mapped / PAGE_SIZE;

    if (tail && tail->free)
        tail->size += mapped;
    else {
        struct kblock *blk = (struct kblock *)old_end;

        blk->prev = tail;
        blk->next = NULL;
        blk->size = mapped - sizeof(*blk);
        blk->free = true;

        if (tail)
            tail->next = blk;
        else
            head = blk;
        
        tail = blk;
    }

    return mapped == bytes ? 0 : -1;
}

static void split(struct kblock *blk, size_t size) {
    if (blk->size < size + sizeof(*blk) + KHEAP_ALIGN)
        return;
    
    struct kblock *rest = (struct kblock *)((uint8_t *)(blk + 1) + size);

    rest->prev = blk;
    rest->next = blk->next;
    rest->size = blk->size - size - sizeof(*rest);
    rest->free = true;

    if (rest->next)
        rest->next->prev = rest;
    else
        tail = rest;
    
    blk->next = rest;
    blk->size = size;
}

static void merge_next(struct kblock *blk) {
    struct kblock *nxt = blk->next;

    blk->size += sizeof(*nxt) + nxt->size;
    blk->next = nxt->next;

    if (blk->next)
        blk->next->prev = blk;
    else
        tail = blk;
}

int kheap_init() {
    return grow(PAGE_SIZE - sizeof(struct kblock));
}

void *kmalloc(size_t size) {
    if (size <= 0)
        return NULL;
    
    size = ALIGN_UP(size, KHEAP_ALIGN);

    uint64_t irq = irq_save();

    spin_lock(&lock);

    struct kblock *blk = head;

    while (blk && !(blk->free && blk->size >= size))
        blk = blk->next;
    
    if (!blk && grow(size) == 0)
        blk = tail;
    
    if (blk) {
        split(blk, size);

        blk->free = false;
    }

    spin_unlock(&lock);
    irq_restore(irq);

    return blk ? (void *)(blk + 1) : NULL;
}

void kfree(void *addr) {
    if (!addr)
        return;
    
    uint64_t irq = irq_save();
    
    spin_lock(&lock);

    uintptr_t ptr = (uintptr_t)addr;

    if (ptr < KHEAP_BASE + sizeof(struct kblock) || ptr >= KHEAP_BASE + kheap_size || ptr % KHEAP_ALIGN)
        serial_write("[E] kheap.c: kfree() -> invalid address\n");
    else {
        struct kblock *blk = (struct kblock *)addr - 1;

        if (blk->free)
            serial_write("[W] kheap.c: kfree() -> attempted double free\n");
        else {
            blk->free = true;

            if (blk->next && blk->next->free)
                merge_next(blk);
            
            if (blk->prev && blk->prev->free)
                merge_next(blk->prev);
        }
    }

    spin_unlock(&lock);
    irq_restore(irq);
}