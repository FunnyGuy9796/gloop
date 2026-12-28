#include "devfs.h"
#include "../output/serial.h"
#include "../output/fbcon.h"
#include "../devices/kbd.h"
#include "../devices/tty.h"
#include "../multi/spinlock.h"
#include "../responses.h"
#include "file.h"
#include "../../third_party/mlibc/sysdeps/gloop/include/abi-bits/errno.h"
#include "../../third_party/mlibc/sysdeps/gloop/include/sys/fbinfo.h"

#define MAX_DEVICES 32
#define NAME_LEN 32

static bool kbd_is_open;
static bool kbd_nonblock;
static spinlock_t kbd_lock;

struct dev_node {
    struct vnode vn;
    char name[NAME_LEN];
    const struct device_ops *ops;
    void *ctx;
};

static struct dev_node nodes[MAX_DEVICES];
static size_t node_count;
static struct vnode root;
static struct filesystem *mounted;

static const struct vnode_ops devfs_vnode_ops;

static struct dev_node *find(const char *name) {
    for (size_t i = 0; i < node_count; i++)
        if (!strcmp(nodes[i].name, name))
            return &nodes[i];

    return NULL;
}

int devfs_register(const char *name, const struct device_ops *ops, void *ctx, size_t size) {
    size_t len = strlen(name);

    if (!len || len >= NAME_LEN || node_count == MAX_DEVICES || find(name))
        return -1;

    struct dev_node *n = &nodes[node_count];

    memcpy(n->name, name, len + 1);

    n->ops = ops;
    n->ctx = ctx;
    n->vn.type = V_DEV;
    n->vn.ops = &devfs_vnode_ops;
    n->vn.fs = mounted;
    n->vn.private = n;
    n->vn.size = size;
    n->vn.ino = ++node_count;

    return 0;
}

static int devfs_lookup(struct vnode *dir, const char *name, struct vnode **out) {
    if (dir->type != V_DIR)
        return -1;

    struct vnode *vn = &root;

    if (strcmp(name, ".") && strcmp(name, "..")) {
        struct dev_node *n = find(name);

        if (!n)
            return -1;

        vn = &n->vn;
    }

    vnode_ref(vn);

    *out = vn;

    return 0;
}

static int devfs_readdir(struct vnode *dir, uint64_t *cookie, struct dirent *out) {
    if (dir->type != V_DIR)
        return -1;

    if (*cookie >= node_count)
        return 0;

    struct dev_node *n = &nodes[*cookie];

    out->ino = *cookie + 1;
    out->type = V_DEV;

    memcpy(out->name, n->name, NAME_LEN);

    (*cookie)++;

    return 1;
}

static ssize_t devfs_read(struct vnode *vn, void *buf, size_t len, uint64_t off) {
    if (vn->type != V_DEV)
        return -1;

    struct dev_node *n = vn->private;

    return n->ops->read ? n->ops->read(n->ctx, buf, len, off) : -1;
}

static ssize_t devfs_write(struct vnode *vn, const void *buf, size_t len, uint64_t off) {
    if (vn->type != V_DEV)
        return -1;

    struct dev_node *n = vn->private;

    return n->ops->write ? n->ops->write(n->ctx, buf, len, off) : -1;
}

static int devfs_mmap(struct vnode *vn, uint64_t off, uint64_t *phys) {
    if (vn->type != V_DEV)
        return -ENODEV;

    struct dev_node *n = vn->private;

    return n->ops->mmap ? n->ops->mmap(n->ctx, off, phys) : -ENODEV;
}

static int devfs_open(struct vnode *vn, int flags) {
    if (vn->type != V_DEV)
        return 0;

    struct dev_node *n = vn->private;

    return n->ops->open ? n->ops->open(n->ctx, flags) : 0;
}

static int devfs_close(struct vnode *vn) {
    if (vn->type != V_DEV)
        return 0;

    struct dev_node *n = vn->private;

    return n->ops->close ? n->ops->close(n->ctx) : 0;
}

static int devfs_ioctl(struct vnode *vn, unsigned long cmd, void *data) {
    if (vn->type != V_DEV)
        return -ENOTTY;

    struct dev_node *n = vn->private;

    return n->ops->ioctl ? n->ops->ioctl(n->ctx, cmd, data) : -ENOTTY;
}

static const struct vnode_ops devfs_vnode_ops = {
    .lookup = devfs_lookup,
    .readdir = devfs_readdir,
    .read = devfs_read,
    .write = devfs_write,
    .mmap = devfs_mmap,
    .open = devfs_open,
    .close = devfs_close,
    .ioctl = devfs_ioctl
};

static int devfs_get_root(struct filesystem *fs, struct vnode **out) {
    (void)fs;

    vnode_ref(&root);

    *out = &root;

    return 0;
}

static const struct fs_ops devfs_fs_ops = {
    .get_root = devfs_get_root,
};

static int devfs_mount(struct filesystem *fs, const void *arg) {
    (void)arg;

    if (mounted)
        return -1;

    mounted = fs;
    fs->ops = &devfs_fs_ops;

    root.type = V_DIR;
    root.ops = &devfs_vnode_ops;
    root.fs = fs;

    for (size_t i = 0; i < node_count; i++)
        nodes[i].vn.fs = fs;

    return 0;
}

const struct fs_type devfs_type = { .name = "devfs", .mount = devfs_mount };

static ssize_t null_read(void *ctx, void *buf, size_t len, uint64_t off) {
    (void)ctx;
    (void)buf;
    (void)len;
    (void)off;

    return 0;
}

static ssize_t null_write(void *ctx, const void *buf, size_t len, uint64_t off) {
    (void)ctx;
    (void)buf;
    (void)off;

    return len;
}

static ssize_t zero_read(void *ctx, void *buf, size_t len, uint64_t off) {
    (void)ctx;
    (void)off;

    memset(buf, 0, len);

    return len;
}

static ssize_t ser_write(void *ctx, const void *buf, size_t len, uint64_t off) {
    (void)ctx;
    (void)off;
    const char *p = buf;
    char chunk[65];

    for (size_t done = 0; done < len;) {
        size_t n = len - done < 64 ? len - done : 64;

        memcpy(chunk, p + done, n);

        chunk[n] = '\0';

        serial_write(chunk);

        done += n;
    }

    return len;
}

static ssize_t fb_read(void *ctx, void *buf, size_t len, uint64_t off) {
    (void)ctx;
    struct limine_framebuffer *fb = responses.fb->framebuffers[0];
    uint64_t size = fb->pitch * fb->height;

    if (off >= size)
        return 0;

    if (len > size - off)
        len = size - off;

    memcpy(buf, (uint8_t *)fb->address + off, len);

    return len;
}

static ssize_t fb_write(void *ctx, const void *buf, size_t len, uint64_t off) {
    (void)ctx;
    struct limine_framebuffer *fb = responses.fb->framebuffers[0];
    uint64_t size = fb->pitch * fb->height;

    if (off >= size)
        return -ENOSPC;

    if (len > size - off)
        len = size - off;

    memcpy((uint8_t *)fb->address + off, buf, len);

    return len;
}

static int fb_mmap(void *ctx, uint64_t off, uint64_t *phys) {
    (void)ctx;
    struct limine_framebuffer *fb = responses.fb->framebuffers[0];

    if (off >= fb->pitch * fb->height)
        return -EINVAL;

    *phys = (uint64_t)fb->address - responses.hhdm->offset + off;

    return 0;
}

static ssize_t fbinfo_read(void *ctx, void *buf, size_t len, uint64_t off) {
    (void)ctx;

    struct limine_framebuffer *fb = responses.fb->framebuffers[0];
    struct fb_info info = {
        .width = fb->width,
        .height = fb->height,
        .pitch = fb->pitch,
        .bpp = fb->bpp,
        .red_shift = fb->red_mask_shift,
        .green_shift = fb->green_mask_shift,
        .blue_shift = fb->blue_mask_shift,
    };

    if (off >= sizeof(info))
        return 0;

    if (len > sizeof(info) - off)
        len = sizeof(info) - off;

    memcpy(buf, (const uint8_t *)&info + off, len);

    return len;
}

static int kbd_open(void *ctx, int flags) {
    (void)ctx;

    if (__atomic_exchange_n(&kbd_is_open, true, __ATOMIC_ACQUIRE))
        return -EBUSY;

    kbd_nonblock = flags & O_NONBLOCK;

    uint8_t sc;
    uint64_t irq = irq_save();

    spin_lock(&kbd_lock);

    while (kbd_buffer_pop(&sc));

    spin_unlock(&kbd_lock);
    irq_restore(irq);

    kbd_set_grab(true);

    return 0;
}

static int kbd_close(void *ctx) {
    (void)ctx;

    kbd_set_grab(false);
    __atomic_store_n(&kbd_is_open, false, __ATOMIC_RELEASE);

    return 0;
}

static ssize_t kbd_buf_read(void *ctx, void *buf, size_t len, uint64_t off) {
    (void)ctx;
    (void)off;

    if (len == 0)
        return 0;

    uint8_t *out = buf;
    size_t n = 0;
    uint8_t sc;

    if (!kbd_nonblock) {
        int rc = kbd_wait();

        if (rc)
            return rc;
    }

    uint64_t irq = irq_save();

    spin_lock(&kbd_lock);

    while (n < len && kbd_buffer_pop(&sc))
        out[n++] = sc;
    
    spin_unlock(&kbd_lock);
    irq_restore(irq);
    
    return n ? (ssize_t)n : -EAGAIN;
}

static ssize_t console_read(void *ctx, void *buf, size_t len, uint64_t off) {
    (void)ctx;
    (void)off;

    if (len == 0)
        return 0;

    return 0;
}

static ssize_t console_write(void *ctx, const void *buf, size_t len, uint64_t off) {
    (void)ctx;
    (void)off;
    const char *p = buf;
    char chunk[65];

    for (size_t done = 0; done < len;) {
        size_t n = len - done < 64 ? len - done : 64;

        memcpy(chunk, p + done, n);

        chunk[n] = '\0';

        fbcon_write(chunk);

        done += n;
    }

    return len;
}

static ssize_t mounts_read(void *ctx, void *buf, size_t len, uint64_t off) {
    (void)ctx;
    char text[512];
    size_t n = 0;

    for (int id = 0; id < MAX_DRIVES; id++) {
        const char *name = vfs_mount_name(id);
        
        if (!name || n + strlen(name) + 16 > sizeof(text))
            continue;

        char digits[10];
        int d = 0, v = id;

        do {
            digits[d++] = '0' + v % 10;
            v /= 10;
        } while (v);

        while (d)
            text[n++] = digits[--d];

        memcpy(text + n, ":/ ", 3);

        n += 3;

        memcpy(text + n, name, strlen(name));

        n += strlen(name);
        text[n++] = '\n';
    }

    if (off >= n)
        return 0;

    if (len > n - off)
        len = n - off;

    memcpy(buf, text + off, len);

    return len;
}

static const struct device_ops null_ops = { .read = null_read, .write = null_write };
static const struct device_ops zero_ops = { .read = zero_read, .write = null_write };
static const struct device_ops serial_ops = { .write = ser_write };
static const struct device_ops fb_ops = { .read = fb_read, .write = fb_write, .mmap = fb_mmap };
static const struct device_ops fbinfo_ops = { .read = fbinfo_read };
static const struct device_ops kbd_ops = { .open = kbd_open, .close = kbd_close, .read = kbd_buf_read };
static const struct device_ops console_ops = { .read = console_read, .write = console_write };
static const struct device_ops tty_ops = { .read = tty_read, .write = tty_write, .ioctl = tty_ioctl };
static const struct device_ops mounts_ops = { .read = mounts_read };

void devfs_init() {
    struct limine_framebuffer *fb = responses.fb->framebuffers[0];

    devfs_register("null", &null_ops, NULL, 0);
    devfs_register("zero", &zero_ops, NULL, 0);
    devfs_register("serial", &serial_ops, NULL, 0);
    devfs_register("fb0", &fb_ops, NULL, fb->pitch * fb->height);
    devfs_register("fbinfo", &fbinfo_ops, NULL, sizeof(struct fb_info));
    devfs_register("kbd", &kbd_ops, NULL, 0);
    devfs_register("console", &console_ops, NULL, 0);
    devfs_register("tty", &tty_ops, NULL, 0);
    devfs_register("mounts", &mounts_ops, NULL, 0);
}