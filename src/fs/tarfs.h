#ifndef TARFS_H
#define TARFS_H

#include <stddef.h>
#include "vfs.h"

struct tar_img {
    const void *base;
    size_t size;
};

struct tar_node {
    struct vnode vn;
    struct tar_node *parent, *children, *next;
    const uint8_t *data;
    char name[256];
};

extern const struct fs_type tarfs_type;

#endif