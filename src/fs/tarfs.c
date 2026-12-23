#include "tarfs.h"
#include "../memory/kheap.h"

#define BLOCK_SIZE 512

static const struct vnode_ops tarfs_vnode_ops;

static struct tar_node *new_node(struct filesystem *fs, struct tar_node *parent, const char *name, size_t len, enum vnode_type type) {
    struct tar_node *node = kmalloc(sizeof(*node));

    if (!node)
        return NULL;
    
    memset(node, 0, sizeof(*node));
    memcpy(node->name, name, len);

    node->vn.type = type;
    node->vn.ops = &tarfs_vnode_ops;
    node->vn.fs = fs;
    node->vn.private = node;
    node->parent = parent ? parent : node;

    if (parent) {
        node->next = parent->children;
        parent->children = node;
    }

    return node;
}

static struct tar_node *child(struct tar_node *dir, const char *name, size_t len) {
    for (struct tar_node *n = dir->children; n; n = n->next) {
        if (!memcmp(n->name, name, len) && n->name[len] == '\0')
            return n;
    }

    return NULL;
}

static void free_tree(struct tar_node *node) {
    while (node->children) {
        struct tar_node *curr = node->children;

        node->children = curr->next;

        free_tree(curr);
    }

    kfree(node);
}

static uint64_t octal(const uint8_t *ptr, size_t len) {
    uint64_t v = 0;
    size_t i = 0;

    while (i < len && ptr[i] == ' ')
        i++;
    
    for (; i < len && ptr[i] >= '0' && ptr[i] <= '7'; i++)
        v = v * 8 + (ptr[i] - '0');
    
    return v;
}

static int checksum_ok(const uint8_t *h) {
    uint64_t sum = 0;

    for (int i = 0; i < BLOCK_SIZE; i++)
        sum += (i >= 148 && i < 156) ? ' ' : h[i];
    
    return sum == octal(h + 148, 8);
}

static void header_path(const uint8_t *h, char *out) {
    size_t n = 0;

    if (!memcmp(h + 257, "ustar\0", 6) && h[345]) {
        for (int i = 0; i < 155 && h[345 + i]; i++)
            out[n++] = h[345 + i];

        out[n++] = '/';
    }

    for (int i = 0; i < 100 && h[i]; i++)
        out[n++] = h[i];
        
    out[n] = '\0';
}

static int add_entry(struct filesystem *fs, const char *path, enum vnode_type type, const uint8_t *data, size_t size) {
    struct tar_node *dir = fs->private;
    const char *p = path;

    for (;;) {
        while (*p == '/')
            p++;

        if (!*p)
            return 0;

        const char *name = p;

        while (*p && *p != '/')
            p++;

        size_t len = p - name;
        const char *rest = p;

        while (*rest == '/')
            rest++;

        int last = !*rest;

        if (len == 1 && name[0] == '.')
            continue;

        if (len == 2 && name[0] == '.' && name[1] == '.')
            return 0;

        struct tar_node *n = child(dir, name, len);

        if (!n) {
            n = new_node(fs, dir, name, len, last ? type : V_DIR);

            if (!n)
                return -1;
        }

        if (last) {
            if (n->vn.type == V_FILE && type == V_FILE) {
                n->data = data;
                n->vn.size = size;
            }

            return 0;
        }

        if (n->vn.type != V_DIR)
            return 0;

        dir = n;
    }
}

static int tarfs_lookup(struct vnode *vdir, const char *name, struct vnode **out) {
    if (vdir->type != V_DIR)
        return -1;

    struct tar_node *dir = vdir->private, *n;
    
    if (!strcmp(name, "."))
        n = dir;
    else if (!strcmp(name, ".."))
        n = dir->parent;
    else
        n = child(dir, name, strlen(name));

    if (!n)
        return -1;

    vnode_ref(&n->vn);

    *out = &n->vn;

    return 0;
}

static int tarfs_readdir(struct vnode *vdir, uint64_t *cookie, struct dirent *out) {
    if (vdir->type != V_DIR)
        return -1;

    struct tar_node *n = ((struct tar_node *)vdir->private)->children;

    for (uint64_t i = 0; n && i < *cookie; i++)
        n = n->next;

    if (!n)
        return 0;

    out->ino = (uint64_t)n;
    out->type = n->vn.type;

    memcpy(out->name, n->name, sizeof(n->name));

    (*cookie)++;

    return 1;
}

static ssize_t tarfs_read(struct vnode *vn, void *buf, size_t len, uint64_t off) {
    if (vn->type != V_FILE)
        return -1;

    if (off >= vn->size)
        return 0;
        
    if (len > vn->size - off)
        len = vn->size - off;

    struct tar_node *n = vn->private;

    memcpy(buf, n->data + off, len);

    return len;
}

static const struct vnode_ops tarfs_vnode_ops = {
    .lookup = tarfs_lookup,
    .readdir = tarfs_readdir,
    .read = tarfs_read,
};

static int tarfs_get_root(struct filesystem *fs, struct vnode **out) {
    struct tar_node *root = fs->private;

    vnode_ref(&root->vn);

    *out = &root->vn;

    return 0;
}

static const struct fs_ops tarfs_fs_ops = {
    .get_root = tarfs_get_root,
};

static int tarfs_mount(struct filesystem *fs, const void *arg) {
    const struct tar_img *img = arg;

    if (!img || !img->base)
        return -1;

    struct tar_node *root = new_node(fs, NULL, "", 0, V_DIR);

    if (!root)
        return -1;

    fs->private = root;
    fs->ops = &tarfs_fs_ops;

    const uint8_t *base = img->base;
    size_t pos = 0;

    while (pos <= img->size && img->size - pos >= BLOCK_SIZE) {
        const uint8_t *h = base + pos;

        if (h[0] == '\0')
            return 0;

        if (memcmp(h + 257, "ustar", 5) || !checksum_ok(h))
            goto fail;

        uint64_t size = octal(h + 124, 12);

        pos += BLOCK_SIZE;

        if (size > img->size - pos)
            goto fail;

        char path[257];

        header_path(h, path);

        char flag = h[156];

        if (flag == '0' || flag == '\0') {
            if (add_entry(fs, path, V_FILE, base + pos, size))
                goto fail;
        } else if (flag == '5') {
            if (add_entry(fs, path, V_DIR, NULL, 0))
                goto fail;
        }

        pos += (size + BLOCK_SIZE - 1) / BLOCK_SIZE * BLOCK_SIZE;
    }

fail:
    free_tree(root);

    return -1;
}

const struct fs_type tarfs_type = { .name = "tarfs", .mount = tarfs_mount };