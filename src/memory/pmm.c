#include <stdbool.h>
#include <stddef.h>
#include "pmm.h"
#include "../responses.h"
#include "../output/serial.h"
#include "../misc.h"
#include "../multi/spinlock.h"
#include "../input/idt.h"

#define BITS_PER_WORD 64ULL

static uint64_t *frames = NULL;
static struct frame *frame_db = NULL;
static uint64_t num_frames = 0;
static uint64_t bitmap_words = 0;
static uint64_t bitmap_base = 0;
static uint64_t total_mem = 0;
static spinlock_t lock;

static inline void set_used(uint64_t f) {
    frames[f / BITS_PER_WORD] |= 1ULL << (f % BITS_PER_WORD);
}

static inline void set_free(uint64_t f) {
    frames[f / BITS_PER_WORD] &= ~(1ULL << (f % BITS_PER_WORD));
}

static inline bool test(uint64_t f) {
    return frames[f / BITS_PER_WORD] & 1ULL << (f % BITS_PER_WORD);
}

static int get_mem() {
    uint64_t highest = 0;

    for (uint64_t i = 0; i < responses.mmap->entry_count; i++) {
        struct limine_memmap_entry *curr = responses.mmap->entries[i];

        if (curr->type == LIMINE_MEMMAP_USABLE)
            total_mem += curr->length;
        else if (curr->type != LIMINE_MEMMAP_BOOTLOADER_RECLAIMABLE)
            continue;
        
        if (curr->base + curr->length > highest)
            highest = curr->base + curr->length;
    }

    num_frames = highest / PAGE_SIZE;
    bitmap_words = (num_frames + BITS_PER_WORD - 1) / BITS_PER_WORD;
    
    uint64_t bitmap_bytes = bitmap_words * sizeof(uint64_t);
    uint64_t meta_bytes = bitmap_bytes + num_frames * sizeof(struct frame);

    for (uint64_t i = 0; i < responses.mmap->entry_count; i++) {
        struct limine_memmap_entry *curr = responses.mmap->entries[i];

        if (curr->type == LIMINE_MEMMAP_USABLE && curr->length >= meta_bytes) {
            bitmap_base = curr->base;
            frames = (uint64_t *)(bitmap_base + responses.hhdm->offset);

            break;
        }
    }

    if (frames == NULL)
        return 1;

    frame_db = (struct frame *)(frames + bitmap_words);

    memset(frames, 0xff, bitmap_bytes);
    memset(frame_db, 0, num_frames * sizeof(struct frame));

    for (uint64_t i = 0; i < responses.mmap->entry_count; i++) {
        struct limine_memmap_entry *curr = responses.mmap->entries[i];

        if (curr->type != LIMINE_MEMMAP_USABLE)
            continue;

        for (uint64_t off = 0; off < curr->length; off += PAGE_SIZE) {
            uint64_t phys = curr->base + off;
            uint64_t f = phys / PAGE_SIZE;

            if (f == 0 || (phys >= bitmap_base && phys < bitmap_base + meta_bytes))
                continue;

            set_free(f);

            frame_db[f].type = FRAME_UNTYPED;
        }
    }

    return 0;
}

int pmm_init() {
    if (get_mem() != 0)
        return 1;
    
    if (!frames || total_mem == 0)
        return 1;

    return 0;
}

uint64_t pmm_alloc(enum frame_type type, uint64_t owner) {
    uint64_t flags = irq_save();

    spin_lock(&lock);

    for (uint64_t i = 0; i < bitmap_words; i++) {
        if (frames[i] == UINT64_MAX)
            continue;

        uint64_t f = i * BITS_PER_WORD + __builtin_ctzll(~frames[i]);

        set_used(f);
        
        frame_db[f] = (struct frame){ .type = type, .owner = owner };

        spin_unlock(&lock);
        irq_restore(flags);

        return f * PAGE_SIZE;
    }

    spin_unlock(&lock);
    irq_restore(flags);

    return 0;
}

void pmm_free(uint64_t phys) {
    uint64_t flags = irq_save();

    spin_lock(&lock);

    struct frame *fr = pmm_frame(phys);

    if (phys % PAGE_SIZE != 0 || !fr || fr->type == FRAME_RESERVED) {
        serial_write("[E] pmm.c: pmm_free() -> invalid or reserved frame\n");
        spin_unlock(&lock);
        irq_restore(flags);

        return;
    }

    if (!test(phys / PAGE_SIZE)) {
        serial_write("[E] pmm.c: pmm_free() -> double free\n");
        spin_unlock(&lock);
        irq_restore(flags);

        return;
    }

    if (fr->map_count != 0) {
        serial_write("[E] pmm.c: pmm_free() -> frame still mapped\n");
        spin_unlock(&lock);
        irq_restore(flags);

        return;
    }

    *fr = (struct frame){ .type = FRAME_UNTYPED };

    set_free(phys / PAGE_SIZE);
    spin_unlock(&lock);
    irq_restore(flags);
}

struct frame *pmm_frame(uint64_t phys) {
    uint64_t f = phys / PAGE_SIZE;

    return f < num_frames ? &frame_db[f] : NULL;
}

uint64_t pmm_alloc_contiguous(enum frame_type type, uint64_t owner, uint64_t count, uint64_t align) {
    if (count == 0 || count > num_frames)
        return 0;

    if (align == 0)
        align = 1;

    if (align & (align - 1))
        return 0;
    
    uint64_t flags = irq_save();

    spin_lock(&lock);

    uint64_t start = 0;

    while (start + count <= num_frames) {
        start = (start + align - 1) & ~(align - 1);

        if (start + count > num_frames)
            break;

        if (start % BITS_PER_WORD == 0 && frames[start / BITS_PER_WORD] == UINT64_MAX) {
            start += BITS_PER_WORD;

            continue;
        }

        uint64_t i;

        for (i = 0; i < count; i++) {
            if (test(start + i))
                break;
        }

        if (i == count) {
            for (uint64_t j = 0; j < count; j++) {
                set_used(start + j);

                frame_db[start + j] = (struct frame){ .type = type, .owner = owner };
            }

            spin_unlock(&lock);
            irq_restore(flags);

            return start * PAGE_SIZE;
        }

        start += i + 1;
    }

    spin_unlock(&lock);
    irq_restore(flags);

    return 0;
}

void pmm_free_contiguous(uint64_t phys, uint64_t count) {
    for (uint64_t i = 0; i < count; i++)
        pmm_free(phys + i * PAGE_SIZE);
}