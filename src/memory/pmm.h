#ifndef PMM_H
#define PMM_H

#include <limine.h>

#define PAGE_SIZE 4096ULL

enum frame_type { FRAME_RESERVED, FRAME_UNTYPED, FRAME_USER, FRAME_PAGE_TABLE, FRAME_KERNEL };

struct frame {
    uint8_t type;
    uint8_t flags;
    uint64_t owner;
    uint32_t map_count;
};

int pmm_init();
uint64_t pmm_alloc(enum frame_type type, uint64_t owner);
void pmm_free(uint64_t phys);
struct frame *pmm_frame(uint64_t phys);
uint64_t pmm_alloc_contiguous(enum frame_type type, uint64_t owner, uint64_t count, uint64_t align);
void pmm_free_contiguous(uint64_t phys, uint64_t count);

#endif