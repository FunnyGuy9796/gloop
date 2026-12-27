#include <stddef.h>
#include "psf.h"
#include "fb.h"
#include "../responses.h"
#include "../fs/vfs.h"
#include "../../third_party/mlibc/sysdeps/gloop/include/abi-bits/errno.h"

uint32_t bg_color = 0x00000000;
uint32_t fg_color = 0xffffffff;
struct psf2 *font = NULL;

static char *data = NULL;
static uint8_t *glyphs = NULL;
static uint32_t *buffer;

int psf2_init(const char *path) {
    size_t file_size;

    data = vfs_read(path, &file_size);

    if (!data)
        return EBADF;

    if (data[0] == 0x36 && data[1] == 0x04)
        return EINVAL;
    
    font = (const void *)data;

    if (font->magic != 0x864ab572)
        return EINVAL;
    
    glyphs = data + font->headersize;
    buffer = responses.fb->framebuffers[0]->address;

    return 0;
}

void psf2_draw_char(unsigned char c, int x, int y) {
    if (c >= font->numglyph)
        c = '?';
    
    const uint8_t *g = glyphs + c * font->bytesperglyph;
    uint32_t stride = (font->width + 7) / 8;
    uint64_t pitch = responses.fb->framebuffers[0]->pitch;

    for (uint32_t row = 0; row < font->height; row++) {
        uint32_t *line = (uint32_t *)((uint8_t *)buffer + (y + row) * pitch) + x;

        for (uint32_t col = 0; col < font->width; col++) {
            int on = g[row * stride + col / 8] & (0x80 >> (col % 8));

            line[col] = on ? fg_color : bg_color;
        }
    }
}