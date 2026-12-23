#ifndef VMM_H
#define VMM_H

#include <stdint.h>
#include "pmm.h"

uint64_t vmm_alloc(enum frame_type type, uint64_t owner);
void vmm_free(uint64_t virt);
uint64_t vmm_hhdm_to_phys(uint64_t virt);
int vmm_map(uint64_t *pml4, uint64_t virt, uint64_t flags, enum frame_type type, uint64_t owner);
void vmm_unmap(uint64_t *pml4, uint64_t virt);
uint64_t vmm_translate(uint64_t *pml4, uint64_t virt); 

#endif