#ifndef FB_H
#define FB_H

#include <limine.h>

extern struct limine_framebuffer *framebuffer;

int fb_init();
void fb_clear(uint32_t color);

#endif