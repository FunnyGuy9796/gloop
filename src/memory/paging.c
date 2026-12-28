#include <stdint.h>
#include <stddef.h>
#include "paging.h"
#include "../input/idt.h"
#include "../multi/spinlock.h"
#include "../responses.h"
#include "pmm.h"
#include "vmm.h"
#include "../userspace/userspace.h"

extern char __text_start[], __text_end[];
extern char __rodata_start[], __rodata_end[];
extern char __data_start[], __data_end[];

uint64_t *kernel_pml4 = NULL;
uint64_t kernel_pml4_phys = 0;

static spinlock_t lock;

static uint64_t *table_virt(uint64_t phys) {
    return (uint64_t *)(phys + responses.hhdm->offset);
}

static uint64_t *next_level(uint64_t *table, size_t idx, uint64_t flags) {
    if (!(table[idx] & PTE_PRESENT)) {
        uint64_t phys = pmm_alloc(FRAME_PAGE_TABLE, 0);

        if (!phys)
            return NULL;

        uint64_t *virt = table_virt(phys);

        for (int i = 0; i < 512; i++)
            virt[i] = 0;

        table[idx] = phys | PTE_PRESENT | PTE_WRITE | (flags & PTE_USER);
    } else if (flags & PTE_USER)
        table[idx] |= PTE_USER;

    return table_virt(table[idx] & PTE_ADDR);
}

static uint64_t *next_level_checked(uint64_t *table, size_t idx) {
    if ((table[idx] & PTE_PRESENT) && (table[idx] & PTE_HUGE))
        return NULL;

    return next_level(table, idx, 0);
}

static void map_section(uint64_t *pml4, uint64_t start, uint64_t end, uint64_t flags) {
    uint64_t v = start;
    uint64_t p = responses.exec_addr->physical_base + (v - responses.exec_addr->virtual_base);

    for (uint64_t off = 0; off < end - v; off += PAGE_SIZE)
        paging_map_page(pml4, v + off, p + off, flags);
}

static void map_1g(uint64_t *pml4, uint64_t virt, uint64_t phys, uint64_t flags) {
    uint64_t *pdpt = next_level_checked(pml4, (virt >> 39) & 0x1ff);

    if (!pdpt)
        return;

    size_t i3 = (virt >> 30) & 0x1ff;

    if (pdpt[i3] & PTE_PRESENT)
        return;

    pdpt[i3] = (phys & PTE_ADDR) | flags | PTE_HUGE | PTE_PRESENT;
}

static void map_2m(uint64_t *pml4, uint64_t virt, uint64_t phys, uint64_t flags) {
    uint64_t *pdpt = next_level_checked(pml4, (virt >> 39) & 0x1ff);

    if (!pdpt)
        return;

    uint64_t *pd = next_level_checked(pdpt, (virt >> 30) & 0x1ff);

    if (!pd)
        return;

    size_t i2 = (virt >> 21) & 0x1ff;

    if (pd[i2] & PTE_PRESENT)
        return;

    pd[i2] = (phys & PTE_ADDR) | flags | PTE_HUGE | PTE_PRESENT;
}

static void map_4k(uint64_t *pml4, uint64_t virt, uint64_t phys, uint64_t flags) {
    uint64_t *pdpt = next_level_checked(pml4, (virt >> 39) & 0x1ff);

    if (!pdpt)
        return;

    uint64_t *pd = next_level_checked(pdpt, (virt >> 30) & 0x1ff);

    if (!pd)
        return;

    uint64_t *pt = next_level_checked(pd, (virt >> 21) & 0x1ff);

    if (!pt)
        return;

    size_t i1 = (virt >> 12) & 0x1ff;
    
    if (pt[i1] & PTE_PRESENT)
        return;

    pt[i1] = (phys & PTE_ADDR) | flags | PTE_PRESENT;
}

static uint64_t *walk_leaf(uint64_t *pml4, uint64_t virt) {
    uint64_t e = pml4[(virt >> 39) & 0x1ff];

    if (!(e & PTE_PRESENT))
        return NULL;

    uint64_t *pdpt = table_virt(e & PTE_ADDR);

    e = pdpt[(virt >> 30) & 0x1ff];

    if (!(e & PTE_PRESENT) || (e & PTE_HUGE))
        return NULL;

    uint64_t *pd = table_virt(e & PTE_ADDR);

    e = pd[(virt >> 21) & 0x1ff];

    if (!(e & PTE_PRESENT) || (e & PTE_HUGE))
        return NULL;

    uint64_t *pt = table_virt(e & PTE_ADDR);
    uint64_t *pte = &pt[(virt >> 12) & 0x1ff];

    return (*pte & PTE_PRESENT) ? pte : NULL;
}

void paging_init() {
    kernel_pml4 = paging_pml4_create(0);

    paging_pml4_kernel(kernel_pml4, 0);

    map_section(kernel_pml4, (uint64_t)__text_start, (uint64_t)__text_end, 0);
    map_section(kernel_pml4, (uint64_t)__rodata_start, (uint64_t)__rodata_end, PTE_NX);
    map_section(kernel_pml4, (uint64_t)__data_start, (uint64_t)__data_end, PTE_WRITE | PTE_NX);

    for (uint64_t i = 0; i < responses.mmap->entry_count; i++) {
        struct limine_memmap_entry *curr = responses.mmap->entries[i];

        switch (curr->type) {
            case LIMINE_MEMMAP_USABLE:
            case LIMINE_MEMMAP_BOOTLOADER_RECLAIMABLE:
            case LIMINE_MEMMAP_EXECUTABLE_AND_MODULES:
            case LIMINE_MEMMAP_ACPI_RECLAIMABLE:
            case LIMINE_MEMMAP_ACPI_NVS: {
                paging_map_hhdm_range(kernel_pml4, curr->base, curr->length, PTE_WRITE | PTE_NX);

                break;
            }

            case LIMINE_MEMMAP_FRAMEBUFFER: {
                uint64_t start = curr->base & ~(SIZE_4K - 1);
                uint64_t end = curr->base + curr->length;

                for (uint64_t p = start; p < end; p += SIZE_4K)
                    map_4k(kernel_pml4, p + responses.hhdm->offset, p, PTE_WRITE | PTE_NX | PTE_PAT | PTE_PWT);

                break;
            }
        }
    }

    kernel_pml4_phys = (uint64_t)kernel_pml4 - responses.hhdm->offset;

    __asm__ volatile ("mov %0, %%cr3" :: "r"(kernel_pml4_phys) : "memory");
}

uint64_t *paging_pml4_create(uint64_t owner) {
    return (uint64_t *)vmm_alloc(FRAME_PAGE_TABLE, owner);
}

void paging_pml4_kernel(uint64_t *pml4, uint64_t owner) {
    for (int i = 256; i < 512; i++) {
        if (pml4[i] & PTE_PRESENT)
            continue;
        
        uint64_t *virt = (uint64_t *)vmm_alloc(FRAME_PAGE_TABLE, owner);

        if (!virt)
            continue;

        pml4[i] = vmm_hhdm_to_phys((uint64_t)virt) | PTE_PRESENT | PTE_WRITE;
    }
}

int map_page_locked(uint64_t *pml4, uint64_t virt, uint64_t phys, uint64_t flags) {
    size_t i1 = (virt >> 12) & 0x1ff;
    uint64_t *pdpt = next_level(pml4, (virt >> 39) & 0x1ff, flags);

    if (!pdpt)
        return -1;

    uint64_t *pd = next_level(pdpt, (virt >> 30) & 0x1ff, flags);

    if (!pd)
        return -1;

    uint64_t *pt = next_level(pd, (virt >> 21) & 0x1ff, flags);

    if (!pt)
        return -1;

    pt[i1] = (phys & PTE_ADDR) | flags | PTE_PRESENT;

    __asm__ volatile ("invlpg (%0)" :: "r"(virt) : "memory");

    return 0;
}

int paging_map_page(uint64_t *pml4, uint64_t virt, uint64_t phys, uint64_t flags) {
    uint64_t irq = irq_save();

    spin_lock(&lock);

    int ret = map_page_locked(pml4, virt, phys, flags);

    spin_unlock(&lock);
    irq_restore(irq);

    return ret;
}

uint64_t paging_translate(uint64_t *pml4, uint64_t virt) {
    uint64_t e = pml4[(virt >> 39) & 0x1ff];

    if (!(e & PTE_PRESENT))
        return 0;

    e = table_virt(e & PTE_ADDR)[(virt >> 30) & 0x1ff];

    if (!(e & PTE_PRESENT))
        return 0;

    if (e & PTE_HUGE)
        return (e & 0x000fffffc0000000ULL) | (virt & (SIZE_1G - 1));

    e = table_virt(e & PTE_ADDR)[(virt >> 21) & 0x1ff];

    if (!(e & PTE_PRESENT))
        return 0;

    if (e & PTE_HUGE)
        return (e & 0x000fffffffe00000ULL) | (virt & (SIZE_2M - 1));

    e = table_virt(e & PTE_ADDR)[(virt >> 12) & 0x1ff];

    if (!(e & PTE_PRESENT))
        return 0;

    return (e & PTE_ADDR) | (virt & (SIZE_4K - 1));
}

uint64_t unmap_page_locked(uint64_t *pml4, uint64_t virt) {
    uint64_t *pte = walk_leaf(pml4, virt);

    if (!pte)
        return 0;
    
    uint64_t entry = *pte;

    *pte = 0;

    __asm__ volatile ("invlpg (%0)" :: "r"(virt) : "memory");

    return (entry & PTE_DEVICE) ? 0 : entry & PTE_ADDR;
}

uint64_t paging_unmap_page(uint64_t *pml4, uint64_t virt) {
    uint64_t irq = irq_save();

    spin_lock(&lock);

    uint64_t phys = unmap_page_locked(pml4, virt);

    spin_unlock(&lock);
    irq_restore(irq);

    return phys;
}

void paging_map_hhdm_range(uint64_t *pml4, uint64_t base, uint64_t length, uint64_t flags) {
    uint64_t phys = base & ~(SIZE_4K - 1);
    uint64_t end  = (base + length + SIZE_4K - 1) & ~(SIZE_4K - 1);

    while (phys < end) {
        uint64_t virt = phys + responses.hhdm->offset;
        uint64_t remaining = end - phys;

        if ((phys & (SIZE_1G - 1)) == 0 && remaining >= SIZE_1G) {
            map_1g(pml4, virt, phys, flags);

            phys += SIZE_1G;
        } else if ((phys & (SIZE_2M - 1)) == 0 && remaining >= SIZE_2M) {
            map_2m(pml4, virt, phys, flags);

            phys += SIZE_2M;
        } else {
            map_4k(pml4, virt, phys, flags);

            phys += SIZE_4K;
        }
    }
}

uint64_t paging_aspace_create(uint64_t owner) {
    uint64_t *pml4 = paging_pml4_create(owner);

    if (!pml4)
        return 0;
    
    for (int i = 256; i < 512; i++)
        pml4[i] = kernel_pml4[i];
    
    return (uint64_t)pml4 - responses.hhdm->offset;
}

static void free_level(uint64_t table_phys, int level) {
    uint64_t *t = table_virt(table_phys);

    for (int i = 0; i < 512; i++) {
        if (!(t[i] & PTE_PRESENT))
            continue;

        uint64_t phys = t[i] & PTE_ADDR;
        
        if (level > 1)
            free_level(phys, level - 1);
        else if (!(t[i] & PTE_DEVICE))
            pmm_free(phys);
    }

    pmm_free(table_phys);
}

void paging_aspace_destroy(uint64_t pml4_phys) {
    uint64_t *pml4 = table_virt(pml4_phys);

    for (int i = 0; i < 256; i++)
        if (pml4[i] & PTE_PRESENT)
            free_level(pml4[i] & PTE_ADDR, 3);

    pmm_free(pml4_phys);
}

int paging_map_user(uint64_t pml4_phys, uint64_t virt, uint64_t phys, uint64_t flags) {
    if (virt >= USER_SPACE_END)
        return -1;

    return paging_map_page(table_virt(pml4_phys), virt, phys, flags | PTE_USER);
}

uint64_t paging_unmap_user(uint64_t pml4_phys, uint64_t virt) {
    if (virt >= USER_SPACE_END)
        return 0;

    return paging_unmap_page(table_virt(pml4_phys), virt);
}

int paging_user_range_ok(uint64_t pml4_phys, uint64_t virt, uint64_t len, int write) {
    if (len == 0)
        return 1;

    if (virt >= USER_SPACE_END || len > USER_SPACE_END - virt)
        return 0;

    uint64_t *pml4 = table_virt(pml4_phys);
    uint64_t first = virt & ~(uint64_t)(PAGE_SIZE - 1);
    uint64_t last  = (virt + len - 1) & ~(uint64_t)(PAGE_SIZE - 1);

    for (uint64_t page = first; ; page += PAGE_SIZE) {
        uint64_t *pte = walk_leaf(pml4, page);

        if (!pte || !(*pte & PTE_USER))
            return 0;

        if (write && !(*pte & PTE_WRITE))
            return 0;

        if (page == last)
            break;
    }

    return 1;
}