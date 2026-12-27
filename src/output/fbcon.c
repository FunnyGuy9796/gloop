#include <stddef.h>
#include "fbcon.h"
#include "psf.h"
#include "../memory/kheap.h"
#include "../responses.h"
#include "../misc.h"

int col = 0;
int row = 0;

static int num_cols = 0;
static int num_rows = 0;
static uint8_t *con_buf;
static bool graphics;

static inline bool is_printable(unsigned char c) {
    return c >= 0x20 && c <= 0x7e;
}

static void put_cell(int r, int c, char ch) {
    con_buf[r * num_cols + c] = ch;

    if (!graphics)
        psf2_draw_char(ch, c * font->width, r * font->height);
}

static void scroll() {
    struct limine_framebuffer *fb = responses.fb->framebuffers[0];
    uint8_t *base = (uint8_t *)fb->address;
    size_t line_bytes = fb->pitch * font->height;
    size_t text_bytes = line_bytes * num_rows;

    memmove(base, base + line_bytes, text_bytes - line_bytes);

    for (int i = 0; i < num_cols; i++)
        put_cell(num_rows - 1, i, ' ');
}

static void newline() {
    col = 0;
    
    if (row + 1 < num_rows)
        row++;
    else
        scroll();
}

static void backspace() {
    if (col > 0) {
        col--;
    } else if (row > 0) {
        row--;
        col = num_cols - 1;
    } else
        return;

    put_cell(row, col, ' ');
}

static void draw_and_advance(char a) {
    if (col >= num_cols)
        newline();

    put_cell(row, col, a);

    col++;
}

static void tab() {
    for (int i = 0; i < 4; i++)
        draw_and_advance(' ');
}

void fbcon_init() {
    uint64_t fb_width = responses.fb->framebuffers[0]->width;
    uint64_t fb_height = responses.fb->framebuffers[0]->height;

    num_cols = fb_width / font->width;
    num_rows = fb_height / font->height;
    con_buf = kmalloc(num_cols * num_rows);

    if (!con_buf)
        panic("fbcon: out of memory");
    
    memset(con_buf, ' ', num_cols * num_rows);
}

void fbcon_put(char a) {
    switch (a) {
        case '\n': {
            newline();

            break;
        }

        case '\r': {
            col = 0;

            break;
        }

        case '\b': {
            backspace();

            break;
        }

        case '\t': {
            tab();

            break;
        }

        default: {
            if (is_printable(a))
                draw_and_advance(a);
        }
    }
}

void fbcon_write(const char *str) {
    while (*str)
        fbcon_put(*str++);
}

void fbcon_set_graphics(bool on) {
    graphics = on;

    struct limine_framebuffer *fb = responses.fb->framebuffers[0];

    memset(fb->address, 0, fb->pitch * fb->height);

    if (on)
        return;

    for (int r = 0; r < num_rows; r++)
        for (int c = 0; c < num_cols; c++)
            psf2_draw_char(con_buf[r * num_cols + c], c * font->width, r * font->height);
}