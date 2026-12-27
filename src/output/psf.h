#ifndef PSF_H
#define PSF_H

#include <stdint.h>

struct psf2 {
    uint32_t magic, version, headersize, flags;
    uint32_t numglyph, bytesperglyph, height, width;
};

extern uint32_t bg_color;
extern uint32_t fg_color;
extern struct psf2 *font;

int psf2_init(const char *path);
void psf2_draw_char(unsigned char c, int x, int y);

#endif