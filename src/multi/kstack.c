#include <stdint.h>
#include <stddef.h>
#include "../memory/pmm.h"
#include "../memory/paging.h"
#include "kstack.h"

static uint64_t next_slot = KSTACK_REGION_BASE;

int kstack_alloc(struct kstack *out, uint64_t owner) {
    uint64_t slot = __atomic_fetch_add(&next_slot, KSTACK_SLOT_SIZE, __ATOMIC_RELAXED);

    if (slot + KSTACK_SLOT_SIZE > KSTACK_REGION_END)
        return 1;
    
    uint64_t stack = slot + PAGE_SIZE;

    for (uint64_t i = 0; i < KSTACK_PAGES; i++) {
        uint64_t phys = pmm_alloc(FRAME_KERNEL, owner);

        if (phys == 0) {
            for (uint64_t j = 0; j < i; j++) {
                uint64_t p = paging_unmap_page(kernel_pml4, stack + j * PAGE_SIZE);

                if (p)
                    pmm_free(p);
            }

            return 1;
        }

        if (paging_map_page(kernel_pml4, stack + i * PAGE_SIZE, phys, PTE_WRITE | PTE_NX) != 0) {
            pmm_free(phys);

            return 1;
        }
    }

    next_slot += KSTACK_SLOT_SIZE;

    uint64_t *p = (uint64_t *)stack;

    for (size_t i = 0; i < KSTACK_SIZE / sizeof(uint64_t); i++)
        p[i] = 0xdeadbeefdeadbeefULL;
    
    out->base = stack;
    out->top = stack + KSTACK_SIZE;

    return 0;
}

void kstack_free(struct kstack *s) {
    for (uint64_t off = 0; off < KSTACK_SIZE; off += PAGE_SIZE) {
        uint64_t phys = paging_unmap_page(kernel_pml4, s->base + off);

        if (phys)
            pmm_free(phys);
    }

    s->base = s->top = 0;
}

uint64_t kstack_high_water(const struct kstack *s) {
    const uint64_t *p = (const uint64_t *)s->base;
    size_t i = 0;

    while (i < KSTACK_SIZE / sizeof(uint64_t) && p[i] == 0xdeadbeefdeadbeefULL)
        i++;
    
    return KSTACK_SIZE - i * sizeof(uint64_t);
}