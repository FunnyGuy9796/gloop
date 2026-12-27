#ifndef VFS_H
#define VFS_H

#include "../misc.h"
#include "kstat.h"

#define MAX_DRIVES 16
#define PATH_LEN 256

struct filesystem;

struct fs_type {
    const char *name;
    int (*mount)(struct filesystem *fs, const void *arg);
};

struct vnode {
    enum vnode_type type;
    size_t size;
    uint32_t refcount;
    uint64_t ino;
    const struct vnode_ops *ops;
    struct filesystem *fs;
    void *private;
};

struct fs_ops {
    int (*get_root)(struct filesystem *fs, struct vnode **out);
    int (*unmount)(struct filesystem *fs);
};

struct filesystem {
    const struct fs_type *type;
    const struct fs_ops *ops;
    uint32_t flags;
    uint32_t active_vnodes;
    void *private;
};

struct dirent {
    uint64_t ino;
    enum vnode_type type;
    char name[256];
};

struct vnode_ops {
    int (*lookup)(struct vnode *dir, const char *name, struct vnode **out);
    int (*create)(struct vnode *dir, const char *name, enum vnode_type type, struct vnode **out);
    int (*unlink)(struct vnode *dir, const char *name);
    int (*readdir)(struct vnode *dir, uint64_t *cookie, struct dirent *out);
    ssize_t (*read)(struct vnode *vn, void *buf, size_t len, uint64_t off);
    ssize_t (*write)(struct vnode *vn, const void *buf, size_t len, uint64_t off);
    int (*mmap)(struct vnode *vn, uint64_t off, uint64_t *phys);
    int (*truncate)(struct vnode *vn, uint64_t size);
    int (*open)(struct vnode *vn, int flags);
    int (*close)(struct vnode *vn);
    int (*ioctl)(struct vnode *vn, unsigned long cmd, void *data);
    int (*release)(struct vnode *vn);
};

void vfs_init();
const char *vfs_mount_name(int id);
int vfs_mount(int drive, const struct fs_type *type, const void *arg);
int vfs_lookup(const char *path, struct vnode **out);
int vfs_get_root(int drive, struct vnode **out);
void vnode_ref(struct vnode *vn);
void vnode_put(struct vnode *vn);

char *vfs_read(const char *path, size_t *out_size);
int vfs_ioctl(struct vnode *vn, unsigned long cmd, void *data);
int vfs_resolve(const char *cwd, const char *path, char out[PATH_LEN]);

#endif