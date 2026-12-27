#ifndef FBCON_H
#define FBCON_H

#include <stdbool.h>

extern int col;
extern int row;

void fbcon_init();
void fbcon_put(char a);
void fbcon_write(const char *str);
void fbcon_set_graphics(bool on);

#endif