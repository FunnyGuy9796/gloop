#include "vmm.h"
#include "paging.h"
#include "../input/idt.h"
#include "../multi/spinlock.h"
#include "../responses.h"

static spinlock_t lock;

static void zero_frame(uint64_t phys) {
    uint64_t *p = (uint64_t *)(phys + responses.hhdm->offset);

    for (int i = 0; i < 512; i++)
        p[i] = 0;
}

uint64_t vmm_alloc(enum frame_type type, uint64_t owner) {
    uint64_t phys = pmm_alloc(type, owner);

    if (!phys)
        return 0;

    zero_frame(phys);

    return phys + responses.hhdm->offset;
}

void vmm_free(uint64_t virt) {
    if (virt)
        pmm_free(virt - responses.hhdm->offset);
}

uint64_t vmm_hhdm_to_phys(uint64_t virt) {
    return virt - responses.hhdm->offset;
}

int vmm_map(uint64_t *pml4, uint64_t virt, uint64_t flags, enum frame_type type, uint64_t owner) {
    uint64_t irq = irq_save();
    int ret = 0;

    spin_lock(&lock);

    if (paging_translate(pml4, virt)) {
        ret = -1;

        goto end;
    }
    
    uint64_t phys = pmm_alloc(type, owner);

    if (!phys) {
        ret = -1;

        goto end;
    }

    zero_frame(phys);
    
    if (paging_map_page(pml4, virt, phys, flags) != 0) {
        pmm_free(phys);
        
        ret = -1;

        goto end;
    }

end:
    spin_unlock(&lock);
    irq_restore(irq);

    return ret;
}

void vmm_unmap(uint64_t *pml4, uint64_t virt) {
    uint64_t irq = irq_save();

    spin_lock(&lock);

    uint64_t phys = paging_unmap_page(pml4, virt);

    if (phys)
        pmm_free(phys);
    
    spin_unlock(&lock);
    irq_restore(irq);
}

uint64_t vmm_translate(uint64_t *pml4, uint64_t virt) {
    return paging_translate(pml4, virt);
}