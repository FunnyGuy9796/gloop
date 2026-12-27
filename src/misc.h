#ifndef MEM_H
#define MEM_H

#include <stdint.h>
#include <stddef.h>
#include <limits.h>

typedef long ssize_t;
#define SSIZE_MAX LONG_MAX

_Static_assert(sizeof(ssize_t) == sizeof(size_t), "ssize_t must match size_t");

static inline void outb(uint16_t port, uint8_t val) {
    __asm__ volatile ("outb %b0, %w1" :: "a"(val), "Nd"(port) : "memory");
}

static inline uint8_t inb(uint16_t port) {
    uint8_t ret;

    __asm__ volatile ("inb %w1, %b0" : "=a"(ret) : "Nd"(port) : "memory");

    return ret;
}

char *itoa(uint64_t value, char *buf, size_t buf_size, unsigned base);
void *memset(void *dst, int c, size_t n);
void *memcpy(void *restrict dst, const void *restrict src, size_t n);
void *memmove(void *dst, const void *src, size_t n);
int memcmp(const void *a, const void *b, size_t n);
char *strcpy(char *restrict dest, const char *restrict src);
int strcmp(const char *s1, const char *s2);
size_t strlen(const char *s);
char *strchr(const char *s, int c);
void panic(const char *msg);

#endif