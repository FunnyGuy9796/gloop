#include <stdbool.h>
#include "vfs.h"
#include "../memory/kheap.h"
#include "../multi/spinlock.h"
#include "../../third_party/mlibc/sysdeps/gloop/include/abi-bits/errno.h"

static struct filesystem *drives[MAX_DRIVES];
static spinlock_t drives_lock, ref_lock;
static bool reserved[MAX_DRIVES];

void vfs_init() {
    memset(drives, 0, sizeof(drives));
}

const char *vfs_mount_name(int id) {
    if (id < 0 || id >= MAX_DRIVES)
        return NULL;

    spin_lock(&drives_lock);

    struct filesystem *fs = drives[id];
    
    spin_unlock(&drives_lock);

    return fs ? fs->type->name : NULL;
}

int vfs_mount(int drive, const struct fs_type *type, const void *arg) {
    if (drive < 0 || drive >= MAX_DRIVES)
        return -1;

    spin_lock(&drives_lock);

    bool busy = drives[drive] || reserved[drive];

    if (!busy)
        reserved[drive] = true;
    
    spin_unlock(&drives_lock);

    if (busy)
        return -1;
    
    struct filesystem *fs = kmalloc(sizeof(*fs));

    if (fs) {
        memset(fs, 0, sizeof(*fs));

        fs->type = type;

        if (type->mount(fs, arg) != 0) {
            kfree(fs);

            fs = NULL;
        }
    }

    spin_lock(&drives_lock);

    drives[drive] = fs;
    reserved[drive] = false;

    spin_unlock(&drives_lock);

    return fs ? 0 : -1;
}

int vfs_lookup(const char *path, struct vnode **out) {
    const char *p = path;
    int drive = 0;
 
    if (*p < '0' || *p > '9')
        return -1;

    while (*p >= '0' && *p <= '9') {
        drive = drive * 10 + (*p++ - '0');

        if (drive >= MAX_DRIVES)
            return -1;
    }

    if (*p++ != ':' || *p != '/')
        return -1;
 
    struct vnode *cur;

    if (vfs_get_root(drive, &cur))
        return -1;
 
    while (*p) {
        while (*p == '/')
            p++;

        if (!*p)
            break;
 
        char name[256];
        size_t len = 0;

        while (*p && *p != '/') {
            if (len == sizeof(name) - 1)
                goto fail;

            name[len++] = *p++;
        }

        name[len] = '\0';
 
        struct vnode *next;

        if (cur->type != V_DIR || cur->ops->lookup(cur, name, &next))
            goto fail;

        vnode_put(cur);

        cur = next;
    }
 
    if (p[-1] == '/' && cur->type != V_DIR)
        goto fail;

    *out = cur;

    return 0;
 
fail:
    vnode_put(cur);

    return -1;
}

int vfs_get_root(int drive, struct vnode **out) {
    if (drive < 0 || drive >= MAX_DRIVES)
        return -1;

    spin_lock(&drives_lock);

    struct filesystem *drv = drives[drive];

    spin_unlock(&drives_lock);

    if (!drv)
        return -1;
    
    return drv->ops->get_root(drv, out);
}

void vnode_ref(struct vnode *vn) {
    spin_lock(&ref_lock);

    if (vn->refcount++ == 0)
        vn->fs->active_vnodes++;

    spin_unlock(&ref_lock);
}

void vnode_put(struct vnode *vn) {
    spin_lock(&ref_lock);

    bool last = --vn->refcount == 0;

    if (last)
        vn->fs->active_vnodes--;

    spin_unlock(&ref_lock);

    if (last && vn->ops->release)
        vn->ops->release(vn);
}

char *vfs_read(const char *path, size_t *out_size) {
    struct vnode *vn;

    if (vfs_lookup(path, &vn) != 0)
        return NULL;
    
    char *buf = NULL;

    if (vn->type != V_FILE || !vn->ops->read)
        goto done;
    
    size_t size = vn->size;

    buf = kmalloc(size + 1);

    if (!buf)
        goto done;
    
    size_t off = 0;

    while (off < size) {
        ssize_t n = vn->ops->read(vn, buf + off, size - off, off);

        if (n <= 0) {
            kfree(buf);
            
            buf = NULL;
            
            goto done;
        }

        off += n;
    }

    buf[size] = '\0';

    if (out_size)
        *out_size = size;

done:
    vnode_put(vn);

    return buf;
}

int vfs_ioctl(struct vnode *vn, unsigned long cmd, void *data) {
    if (!vn->ops->ioctl)
        return -ENOTTY;

    return vn->ops->ioctl(vn, cmd, data);
}

int vfs_resolve(const char *cwd, const char *path, char out[PATH_LEN]) {
    size_t d = 0;

    while (path[d] >= '0' && path[d] <= '9')
        d++;
    
    bool has_mount = d && path[d] == ':';
    const char *src = has_mount ? path : cwd;
    size_t root = strchr(src, ':') - src + 1;

    if (root + 2 > PATH_LEN)
        return -ENAMETOOLONG;
    
    memcpy(out, src, root);

    out[root] = '/';

    size_t len = root + 1;
    const char *parts[2] = {
        !has_mount && path[0] != '/' ? cwd + root : "",
        has_mount ? path + root : path
    };

    for (int i = 0; i < 2; i++) {
        for (const char *p = parts[i]; *p;) {
            size_t n = 0;

            while (p[n] && p[n] != '/')
                n++;
            
            if (n == 2 && p[0] == '.' && p[1] == '.') {
                while (len > root + 1 && out[len - 1] != '/')
                    len--;
                
                if (len > root + 1)
                    len--;
            } else if (n && !(n == 1 && p[0] == '.')) {
                bool slash = len > root + 1;

                if (len + slash + n >= PATH_LEN)
                    return -ENAMETOOLONG;
                
                if (slash)
                    out[len++] = '/';
                
                memcpy(out + len, p, n);

                len += n;
            }

            p += n;

            if (*p == '/')
                p++;
        }
    }

    out[len] = '\0';

    return 0;
}