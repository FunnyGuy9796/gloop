#include <stdbool.h>
#include "file.h"
#include "../memory/kheap.h"
#include "../../third_party/mlibc/sysdeps/gloop/include/abi-bits/errno.h"

int file_open(const char *path, uint32_t flags, struct file **out) {
    uint32_t mode = flags & O_ACCMODE;

    if (mode == O_ACCMODE || (flags & ~(O_ACCMODE | O_APPEND | O_NONBLOCK)))
        return -EINVAL;

    struct vnode *vn;

    if (vfs_lookup(path, &vn))
        return -ENOENT;

    int err = 0;
    struct file *f = NULL;

    if (mode != O_RDONLY) {
        if (vn->type == V_DIR)
            err = -EISDIR;

        else if (!vn->ops->write)
            err = -EROFS;
    }

    if (!err && !(f = kmalloc(sizeof(*f))))
        err = -ENOMEM;

    if (!err && vn->ops->open)
        err = vn->ops->open(vn, flags);

    if (err) {
        if (f)
            kfree(f);

        vnode_put(vn);

        return err;
    }

    memset(f, 0, sizeof(*f));

    f->vnode = vn;
    f->flags = flags;
    f->refcount = 1;
    *out = f;

    return 0;
}

void file_put(struct file *f) {
    spin_lock(&f->lock);

    bool last = --f->refcount == 0;

    spin_unlock(&f->lock);

    if (!last)
        return;

    if (f->vnode->ops->close)
        f->vnode->ops->close(f->vnode);

    vnode_put(f->vnode);
    kfree(f);
}

void file_ref(struct file *f) {
    spin_lock(&f->lock);

    f->refcount++;

    spin_unlock(&f->lock);
}

int64_t file_seek(struct file *f, int64_t offset, int whence) {
    int64_t base, pos;

    if (f->vnode->type == V_DEV && f->vnode->size == 0)
        return -ESPIPE;

    spin_lock(&f->lock);

    switch (whence) {
        case SEEK_SET: {
            base = 0;
            
            break;
        }
        
        case SEEK_CUR: {
            base = f->offset;
            
            break;
        }
        
        case SEEK_END: {
            base = f->vnode->size;
            
            break;
        }
        
        default: {
            pos = -EINVAL;
            
            goto out;
        }
    }

    if (__builtin_add_overflow(base, offset, &pos) || pos < 0)
        pos = -EINVAL;
    else
        f->offset = pos;

out:
    spin_unlock(&f->lock);

    return pos;
}