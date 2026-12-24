#ifndef PAGING_H
#define PAGING_H

#include <limine.h>

#define PTE_PRESENT (1ULL << 0)
#define PTE_WRITE (1ULL << 1)
#define PTE_USER (1ULL << 2)
#define PTE_NX (1ULL << 63)
#define PTE_PWT (1ULL << 3)
#define PTE_PCD (1ULL << 4)
#define PTE_ADDR 0x000ffffffffff000ULL
#define PTE_HUGE (1ULL << 7)
#define PTE_PAT (1ULL << 7)
#define PTE_DEVICE (1ULL << 9)
#define SIZE_4K 0x1000ULL
#define SIZE_2M 0x200000ULL
#define SIZE_1G 0x40000000ULL

extern uint64_t *kernel_pml4;
extern uint64_t kernel_pml4_phys;

void paging_init();
uint64_t *paging_pml4_create(uint64_t owner);
int paging_map_page(uint64_t *pml4, uint64_t virt, uint64_t phys, uint64_t flags);
uint64_t paging_unmap_page(uint64_t *pml4, uint64_t virt);
uint64_t paging_translate(uint64_t *pml4, uint64_t virt);
void paging_map_hhdm_range(uint64_t *pml4, uint64_t base, uint64_t length, uint64_t flags);
uint64_t paging_aspace_create(uint64_t owner);
void paging_aspace_destroy(uint64_t pml4_phys);
int paging_map_user(uint64_t pml4_phys, uint64_t virt, uint64_t phys, uint64_t flags);
uint64_t paging_unmap_user(uint64_t pml4_phys, uint64_t virt);
int paging_user_range_ok(uint64_t pml4_phys, uint64_t virt, uint64_t len, int write);

#endif