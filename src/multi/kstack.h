#ifndef KSTACK_H
#define KSTACK_H

struct kstack {
    uint64_t base;
    uint64_t top;
};

#define KSTACK_PAGES 4
#define KSTACK_SIZE (KSTACK_PAGES * PAGE_SIZE)
#define KSTACK_SLOT_SIZE (KSTACK_SIZE + PAGE_SIZE)
#define KSTACK_REGION_BASE 0xffffc00000000000ULL
#define KSTACK_REGION_END 0xffffc08000000000ULL

int kstack_alloc(struct kstack *out, uint64_t owner);
void kstack_free(struct kstack *s);
uint64_t kstack_high_water(const struct kstack *s);

#endif