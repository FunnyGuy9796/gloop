#ifndef RESPONSES_H
#define RESPONSES_H

#include <limine.h>

struct limine_responses {
    struct limine_hhdm_response *hhdm;
    struct limine_framebuffer_response *fb;
    struct limine_memmap_response *mmap;
    struct limine_executable_address_response *exec_addr;
    struct limine_module_response *mods;
    struct limine_mp_response *mp;
};

extern struct limine_responses responses;

#endif