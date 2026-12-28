#include "misc.h"
#include "output/serial.h"

char *itoa(uint64_t value, char *buf, size_t buf_size, unsigned base) {
    static const char digits[] = "0123456789abcdefghijklmnopqrstuvwxyz";

    if (buf == NULL || buf_size < 2 || base < 2 || base > 36)
        return NULL;

    char *p = buf + buf_size - 1;

    *p = '\0';

    do {
        if (p == buf)
            return NULL;
            
        *--p = digits[value % base];
        value /= base;
    } while (value != 0);

    char *dst = buf;

    while ((*dst++ = *p++) != '\0');

    return buf;
}

void *memset(void *dst, int c, size_t n) {
    unsigned char *d = dst;

    while (n--)
        *d++ = (unsigned char)c;

    return dst;
}

void *memcpy(void *restrict dst, const void *restrict src, size_t n) {
    unsigned char *d = dst;
    const unsigned char *s = src;

    while (n--)
        *d++ = *s++;

    return dst;
}

void *memmove(void *dst, const void *src, size_t n) {
    unsigned char *d = dst;
    const unsigned char *s = src;

    if ((uintptr_t)d < (uintptr_t)s) {
        while (n--)
            *d++ = *s++;
    } else {
        while (n--)
            d[n] = s[n];
    }

    return dst;
}

int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = a, *y = b;

    for (; n; n--, x++, y++)
        if (*x != *y)
            return *x - *y;

    return 0;
}

char *strcpy(char *restrict dest, const char *restrict src) {
    char *d = dest;

    while ((*d++ = *src++) != '\0');

    return dest;
}

int strcmp(const char *s1, const char *s2) {
    while (*s1 && *s1 == *s2) {
        s1++;
        s2++;
    }

    return (unsigned char)*s1 - (unsigned char)*s2;
}

size_t strlen(const char *s) {
    const char *p = s;

    while (*p)
        p++;

    return (size_t)(p - s);
}

char *strchr(const char *s, int c) {
    const char ch = (char)c;

    for (;; ++s) {
        if (*s == ch)
            return (char *)s;
            
        if (*s == '\0')
            return NULL;
    }
}

void panic(const char *msg) {
    panic_begin();
    serial_write("\nKERNEL PANIC: ");
    serial_write(msg);
    serial_write("\n");

    for (;;)
        __asm__ volatile ("cli; hlt");
}