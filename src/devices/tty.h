#ifndef TTY_H
#define TTY_H

#include <stddef.h>
#include "../multi/threads.h"
#include "../multi/spinlock.h"
#include "../../third_party/mlibc/sysdeps/gloop/include/abi-bits/termios.h"

#define LINE_MAX_LEN 256
#define RBUF_SIZE 1024

struct tty {
    struct termios termios;
    char line[LINE_MAX_LEN];
    size_t line_len;
    char rbuf[RBUF_SIZE];
    size_t head, tail;
    struct waitq readers;
    spinlock_t lock;
    void (*write)(struct tty *t, const char *s, size_t n);
};

extern struct process *graphics_owner;

void tty_input(char c);
ssize_t tty_read(void *ctx, void *buf, size_t len, uint64_t off);
ssize_t tty_write(void *ctx, const void *buf, size_t len, uint64_t off);
int tty_ioctl(void *ctx, unsigned long req, void *arg);

#endif