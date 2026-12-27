#ifndef DEVFS_H
#define DEVFS_H

#include "vfs.h"

struct device_ops {
    ssize_t (*read)(void *ctx, void *buf, size_t len, uint64_t off);
    ssize_t (*write)(void *ctx, const void *buf, size_t len, uint64_t off);
    int (*mmap)(void *ctx, uint64_t off, uint64_t *phys);
    int (*open)(void *ctx, int flags);
    int (*close)(void *ctx);
    int (*ioctl)(void *ctx, unsigned long cmd, void *data);
};

extern const struct fs_type devfs_type;

int devfs_register(const char *name, const struct device_ops *ops, void *ctx, size_t size);
void devfs_init();

#endif