#ifndef KBD_H
#define KBD_H

#include <stdbool.h>
#include "../input/idt.h"

int kbd_wait();
int kbd_read_data();
void kbd_cmd(uint8_t c);
void kbd_data(uint8_t d);
void kbd_flush();
bool kbd_init();
bool kbd_buffer_pop(uint8_t *sc);
void kbd_set_grab(bool on);
void kbd_isr(struct interrupt_frame *f);

#endif