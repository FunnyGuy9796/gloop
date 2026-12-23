#include <stddef.h>
#include "fb.h"
#include "../responses.h"

struct limine_framebuffer *framebuffer;

int fb_init() {
    framebuffer = responses.fb->framebuffers[0];

    if (framebuffer->memory_model != LIMINE_FRAMEBUFFER_RGB || framebuffer->bpp != 32)
        return 1;

    return 0;
}

void fb_clear(uint32_t color) {
    volatile uint32_t *fb_ptr = framebuffer->address;

    for (size_t y = 0; y < framebuffer->height; y++) {
        for (size_t x = 0; x < framebuffer->width; x++)
            fb_ptr[y * (framebuffer->pitch / 4) + x] = color;
    }
}