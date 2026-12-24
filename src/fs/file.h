#ifndef FILE_H
#define FILE_H

#include "vfs.h"
#include "../multi/spinlock.h"

#define O_RDONLY 0
#define O_WRONLY 1
#define O_RDWR 2
#define O_ACCMODE 3
#define O_APPEND 0x400
#define O_NONBLOCK 0x800

#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

struct file {
    struct vnode *vnode;
    uint64_t offset;
    uint32_t flags;
    uint32_t refcount;
    spinlock_t lock;
};

int file_open(const char *path, uint32_t flags, struct file **out);
void file_put(struct file *f);
void file_ref(struct file *f);
int64_t file_seek(struct file *f, int64_t offset, int whence);

#endif