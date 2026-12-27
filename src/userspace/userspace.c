#include <stdint.h>
#include "userspace.h"
#include "syscall_nums.h"
#include "../misc.h"
#include "../input/idt.h"
#include "../input/lapic.h"
#include "../output/serial.h"
#include "../multi/threads.h"
#include "../memory/pmm.h"
#include "../memory/paging.h"
#include "../memory/vmm.h"
#include "../memory/kheap.h"
#include "../fs/vfs.h"
#include "../fs/file.h"
#include "../fs/kstat.h"
#include "../fs/kdirent.h"
#include "../time.h"
#include "../devices/tsc.h"
#include "../../third_party/mlibc/sysdeps/gloop/include/abi-bits/errno.h"

#define MSR_EFER 0xc0000080
#define MSR_STAR 0xc0000081
#define MSR_LSTAR 0xc0000082
#define MSR_SFMASK 0xc0000084
#define MSR_FS_BASE 0xc0000100

#define SPAWN_PATH_MAX 256
#define SPAWN_STR_BYTES 4096

#define MMAP_END (USER_STACK_TOP - (USER_STACK_PAGES + 1) * (uint64_t)PAGE_SIZE)

struct spawn_args {
    char path[SPAWN_PATH_MAX];
    char *argv[MAX_ARGS + 1];
    char *envp[MAX_ARGS + 1];
    char strings[SPAWN_STR_BYTES];
};

uint64_t syscall_kernel_rsp;
uint64_t syscall_user_rsp;

extern void syscall_entry();

int copy_from_user(void *dst, const void *usrc, uint64_t len) {
    if (!paging_user_range_ok(curr_thread->owner->pml4_phys, (uint64_t)usrc, len, 0))
        return -1;

    memcpy(dst, usrc, len);

    return 0;
}

int copy_to_user(void *udst, const void *src, uint64_t len) {
    if (!paging_user_range_ok(curr_thread->owner->pml4_phys, (uint64_t)udst, len, 1))
        return -1;

    memcpy(udst, src, len);

    return 0;
}

static long copy_string_from_user(char *dst, const char *usrc, size_t max) {
    for (size_t i = 0; i < max; i++) {
        if (copy_from_user(&dst[i], usrc + i, 1) == -1)
            return -EFAULT;

        if (dst[i] == '\0')
            return (long)(i + 1);
    }

    return -E2BIG;
}

static int copy_string_array(char *const *uarr, char **out, char *strings, size_t *used) {
    size_t n = 0;

    while (uarr) {
        const char *ustr;

        if (copy_from_user(&ustr, &uarr[n], sizeof(ustr)) == -1)
            return -EFAULT;

        if (!ustr)
            break;

        if (n == MAX_ARGS)
            return -E2BIG;

        long len = copy_string_from_user(strings + *used, ustr, SPAWN_STR_BYTES - *used);

        if (len < 0)
            return len;

        out[n++] = strings + *used;
        *used += len;
    }

    out[n] = NULL;

    return 0;
}

static struct file *fd_get(int fd) {
    if (fd < 0 || fd >= MAX_FDS)
        return NULL;

    struct process *p = curr_thread->owner;

    spin_lock(&p->fds_lock);

    struct file *f = p->fds[fd];

    if (f)
        file_ref(f);
        
    spin_unlock(&p->fds_lock);

    return f;
}

static void user_unmap_page(struct process *p, uint64_t va) {
    uint64_t phys = paging_unmap_user(p->pml4_phys, va);

    if (phys)
        pmm_free(phys);
}

static int64_t sys_vm_map(uint64_t len, int prot) {
    struct process *p = curr_thread->owner;

    if (len == 0 || len > (1ULL << 40))
        return -EINVAL;

    len = (len + PAGE_SIZE - 1) & ~(uint64_t)(PAGE_SIZE - 1);

    uint64_t flags = irq_save();

    if (len > MMAP_END - p->mmap_next) {
        irq_restore(flags);

        return -ENOMEM;
    }

    uint64_t base = p->mmap_next;

    p->mmap_next += len;

    irq_restore(flags);

    if (prot == PROT_NONE)
        return base;

    uint64_t pte = PTE_USER;

    if (prot & PROT_WRITE)
        pte |= PTE_WRITE;

    if (!(prot & PROT_EXEC))
        pte |= PTE_NX;

    for (uint64_t off = 0; off < len; off += PAGE_SIZE) {
        if (thread_map_user_frame(p, base + off, NULL, 0, pte) != 0) {
            for (uint64_t u = 0; u < off; u += PAGE_SIZE)
                user_unmap_page(p, base + u);

            return -ENOMEM;
        }
    }

    return base;
}

static int64_t sys_mmap_file(uint64_t len, int prot, int flags, int fd, int64_t off) {
    if (flags != MAP_SHARED || prot == PROT_NONE || len == 0 || len > (1ULL << 40) || off < 0 || off % PAGE_SIZE)
        return -EINVAL;

    struct file *f = fd_get(fd);

    if (!f)
        return -EBADF;

    struct process *p = curr_thread->owner;
    struct vnode *vn = f->vnode;
    uint64_t mask = PAGE_SIZE - 1;
    uint64_t size = (vn->size + mask) & ~mask;
    int64_t ret = -EINVAL;

    len = (len + mask) & ~mask;

    if ((f->flags & O_ACCMODE) == O_WRONLY || ((prot & PROT_WRITE) && (f->flags & O_ACCMODE) != O_RDWR)) {
        ret = -EACCES;

        goto out;
    }

    if (!vn->ops->mmap) {
        ret = -ENODEV;

        goto out;
    }

    if ((uint64_t)off > size || len > size - off)
        goto out;

    ret = sys_vm_map(len, PROT_NONE);

    if (ret < 0)
        goto out;

    uint64_t pte = PTE_USER | PTE_NX | PTE_DEVICE | PTE_PAT | PTE_PWT;

    if (prot & PROT_WRITE)
        pte |= PTE_WRITE;

    for (uint64_t i = 0; i < len; i += PAGE_SIZE) {
        uint64_t phys;
        int err = vn->ops->mmap(vn, off + i, &phys);

        if (!err && paging_map_user(p->pml4_phys, ret + i, phys, pte))
            err = -ENOMEM;

        if (err) {
            for (uint64_t u = 0; u < i; u += PAGE_SIZE)
                user_unmap_page(p, ret + u);

            ret = err;

            break;
        }
    }

out:
    file_put(f);

    return ret;
}

static int64_t sys_mmap(uint64_t addr, uint64_t len, int prot, int flags, int fd, int64_t off) {
    (void)addr;

    if (prot & ~(PROT_READ | PROT_WRITE | PROT_EXEC))
        return -EINVAL;

    if (!(flags & MAP_ANONYMOUS))
        return sys_mmap_file(len, prot, flags, fd, off);

    if (flags & ~(MAP_PRIVATE | MAP_ANONYMOUS))
        return -EINVAL;

    if (fd != -1 || off != 0)
        return -EINVAL;

    return sys_vm_map(len, prot);
}

static int64_t sys_munmap(uint64_t addr, uint64_t len) {
    struct process *p = curr_thread->owner;

    if (len == 0 || (addr & (PAGE_SIZE - 1)))
        return -EINVAL;

    len = (len + PAGE_SIZE - 1) & ~(uint64_t)(PAGE_SIZE - 1);

    if (addr < MMAP_BASE || addr > p->mmap_next || len > p->mmap_next - addr)
        return -EINVAL;

    for (uint64_t off = 0; off < len; off += PAGE_SIZE)
        user_unmap_page(p, addr + off);

    return 0;
}

static int64_t sys_thread_create(uint64_t entry, uint64_t arg, uint64_t stack_top, uint64_t tls) {
    struct process *p = curr_thread->owner;

    if (!entry || !paging_user_range_ok(p->pml4_phys, entry, 1, 0))
        return -EINVAL;

    if ((stack_top & 15) || stack_top < 16 || stack_top >= USER_SPACE_END)
        return -EINVAL;

    if (tls >= USER_SPACE_END)
        return -EINVAL;

    uint64_t zero = 0;

    if (copy_to_user((void *)(stack_top - 8), &zero, sizeof(zero)) != 0)
        return -EFAULT;

    return thread_create_user(p, entry, stack_top - 8, arg, tls);
}

static int64_t sys_spawn(const char *upath, char *const *uargv, char *const *uenvp) {
    int64_t ret = -1;
    char *img = NULL;
    size_t size, used = 0;
    struct spawn_args *args = kmalloc(sizeof(*args));
    char cwd[PATH_LEN], resolved[PATH_LEN];

    if (!args) {
        ret = -ENOMEM;

        goto out;
    }

    long n = copy_string_from_user(args->path, upath, sizeof(args->path));

    if (n < 0) {
        ret = n == -E2BIG ? -ENAMETOOLONG : n;
        
        goto out;
    }

    struct process *curr = curr_thread->owner;

    spin_lock(&curr->fds_lock);
    strcpy(cwd, curr->cwd);
    spin_unlock(&curr->fds_lock);

    int err = vfs_resolve(cwd, args->path, resolved);
    
    if (err) {
        ret = err;
        
        goto out;
    }

    err = copy_string_array(uargv, args->argv, args->strings, &used);

    if (!err)
        err = copy_string_array(uenvp, args->envp, args->strings, &used);

    if (err) {
        ret = err;
        
        goto out;
    }

    img = vfs_read(resolved, &size);

    if (!img) {
        ret = -ENOENT;
        
        goto out;
    }

    struct process *proc = proc_create(img, size, resolved, args->argv, args->envp, &err);

    ret = proc ? (int64_t)proc->pid : err;

out:
    if (img)
        kfree(img);
    
    kfree(args);

    return ret;
}

static int64_t sys_set_fs_base(uint64_t addr) {
    if (addr >= USER_SPACE_END)
        return -EINVAL;

    uint64_t flags = irq_save();

    curr_thread->user_fs = addr;

    wrmsr(MSR_FS_BASE, addr);
    irq_restore(flags);

    return 0;
}

static int64_t sys_open(const char *upath, uint32_t flags) {
    char path[PATH_LEN], cwd[PATH_LEN], resolved[PATH_LEN];
    long n = copy_string_from_user(path, upath, sizeof(path));

    if (n < 0)
        return n == -E2BIG ? -ENAMETOOLONG : n;
    
    struct process *proc = curr_thread->owner;

    spin_lock(&proc->fds_lock);
    strcpy(cwd, proc->cwd);
    spin_unlock(&proc->fds_lock);

    int err = vfs_resolve(cwd, path, resolved);
    
    if (err)
        return err;

    struct file *f;
    
    err = file_open(resolved, flags, &f);

    if (err)
        return err;

    struct process *p = curr_thread->owner;
    int64_t fd = -EMFILE;

    spin_lock(&p->fds_lock);

    for (int i = 0; i < MAX_FDS; i++) {
        if (!p->fds[i]) {
            p->fds[i] = f;
            fd = i;

            break;
        }
    }

    spin_unlock(&p->fds_lock);

    if (fd < 0)
        file_put(f);
        
    return fd;
}

static int64_t sys_write(int fd, const void *buf, size_t count) {
    char tmp[256];

    if (count > sizeof(tmp))
        count = sizeof(tmp);

    struct file *f = fd_get(fd);
    
    if (!f)
        return -EBADF;

    struct vnode *vn = f->vnode;
    int64_t ret;

    if ((f->flags & O_ACCMODE) == O_RDONLY || !vn->ops->write)
        ret = -EBADF;
    else if (copy_from_user(tmp, buf, count))
        ret = -EFAULT;
    else {
        if (f->flags & O_APPEND)
            f->offset = vn->size;

        ret = vn->ops->write(vn, tmp, count, f->offset);

        if (ret > 0)
            f->offset += ret;
    }

    file_put(f);

    return ret;
}

static int64_t sys_read(int fd, void *buf, size_t count) {
    char tmp[256];

    if (count > sizeof(tmp))
        count = sizeof(tmp);

    struct file *f = fd_get(fd);
    
    if (!f)
        return -EBADF;

    struct vnode *vn = f->vnode;
    int64_t ret;

    if ((f->flags & O_ACCMODE) == O_WRONLY || !vn->ops->read)
        ret = -EBADF;
    else {
        ret = vn->ops->read(vn, tmp, count, f->offset);

        if (ret > 0) {
            if (copy_to_user(buf, tmp, ret))
                ret = -EFAULT;
            else
                f->offset += ret;
        }
    }

    file_put(f);

    return ret;
}

static int64_t sys_seek(int fd, int64_t offset, int whence) {
    struct file *f = fd_get(fd);

    if (!f)
        return -EBADF;
    
    int64_t ret = file_seek(f, offset, whence);

    file_put(f);

    return ret;
}

static int64_t sys_close(int fd) {
    if (fd < 0 || fd >= MAX_FDS)
        return -EBADF;
    
    struct process *proc = curr_thread->owner;

    spin_lock(&proc->fds_lock);

    struct file *file = proc->fds[fd];

    proc->fds[fd] = NULL;

    spin_unlock(&proc->fds_lock);

    if (!file)
        return -EBADF;
    
    file_put(file);

    return 0;
}

static int stat_vnode(struct vnode *vn, struct kstat *ust) {
    struct kstat st;

    memset(&st, 0, sizeof(st));

    st.ino = vn->ino;
    st.size = vn->size;
    st.type = vn->type;

    return copy_to_user(ust, &st, sizeof(st)) ? -EFAULT : 0;
}

static int64_t sys_stat(const char *upath, struct kstat *ust) {
    char path[PATH_LEN], cwd[PATH_LEN], resolved[PATH_LEN];
    struct vnode *vn;
    long n = copy_string_from_user(path, upath, sizeof(path));

    if (n < 0)
        return n == -E2BIG ? -ENAMETOOLONG : n;
    
    struct process *proc = curr_thread->owner;

    spin_lock(&proc->fds_lock);
    strcpy(cwd, proc->cwd);
    spin_unlock(&proc->fds_lock);

    int err = vfs_resolve(cwd, path, resolved);
    
    if (err)
        return err;

    if (vfs_lookup(resolved, &vn))
        return -ENOENT;

    int64_t ret = (int64_t)stat_vnode(vn, ust);

    vnode_put(vn);

    return ret;
}

static int64_t sys_fstat(int fd, struct kstat *ust) {
    struct file *f = fd_get(fd);

    if (!f)
        return -EBADF;

    int64_t ret = (int64_t)stat_vnode(f->vnode, ust);

    file_put(f);

    return ret;
}

static long sys_ioctl(int fd, unsigned long cmd, void *uarg) {
    struct file *f = fd_get(fd);

    if (!f)
        return -EBADF;

    long ret = vfs_ioctl(f->vnode, cmd, uarg);

    file_put(f);

    return ret;
}

static int64_t sys_chdir(const char *upath) {
    char path[PATH_LEN], cwd[PATH_LEN], resolved[PATH_LEN];
    long n = copy_string_from_user(path, upath, sizeof(path));

    if (n < 0)
        return n == -E2BIG ? -ENAMETOOLONG : n;
    
    if (path[0] == '\0')
        return -ENOENT;
    
    struct process *proc = curr_thread->owner;

    spin_lock(&proc->fds_lock);
    strcpy(cwd, proc->cwd);
    spin_unlock(&proc->fds_lock);

    int err = vfs_resolve(cwd, path, resolved);
    
    if (err)
        return err;
    
    struct vnode *vn;

    if (vfs_lookup(resolved, &vn))
        return -ENOENT;
    
    bool is_dir = vn->type == V_DIR;

    vnode_put(vn);

    if (!is_dir)
        return -ENOTDIR;

    spin_lock(&proc->fds_lock);
    strcpy(proc->cwd, resolved);
    spin_unlock(&proc->fds_lock);

    return 0;
}

static int64_t sys_getcwd(char *ubuf, size_t size) {
    char cwd[PATH_LEN];
    struct process *proc = curr_thread->owner;

    spin_lock(&proc->fds_lock);
    strcpy(cwd, proc->cwd);
    spin_unlock(&proc->fds_lock);

    size_t len = strlen(cwd) + 1;

    if (len > size)
        return -ERANGE;
    
    if (copy_to_user(ubuf, cwd, len))
        return -EFAULT;
    
    return 0;
}

static int64_t sys_readdir(int fd, struct kdirent *uent) {
    struct file *f = fd_get(fd);

    if (!f)
        return -EBADF;

    struct vnode *vn = f->vnode;
    int64_t ret = -ENOTDIR;

    if (vn->type == V_DIR && vn->ops->readdir) {
        struct dirent d;

        memset(&d, 0, sizeof(d));

        uint64_t cookie = f->offset;

        ret = vn->ops->readdir(vn, &cookie, &d);

        if (ret == 1) {
            struct kdirent k = { .ino = d.ino, .type = d.type };

            for (size_t i = 0; i < sizeof(k.name) - 1 && i < sizeof(d.name) && d.name[i]; i++)
                k.name[i] = d.name[i];

            if (copy_to_user(uent, &k, sizeof(k)))
                ret = -EFAULT;
            else
                f->offset = cookie;
        }
    }

    file_put(f);

    return ret;
}

void syscall_init() {
    wrmsr(MSR_EFER, rdmsr(MSR_EFER) | 1);
    wrmsr(MSR_STAR, ((uint64_t)0x10 << 48) | ((uint64_t)0x08 << 32));
    wrmsr(MSR_LSTAR, (uint64_t)syscall_entry);
    wrmsr(MSR_SFMASK, (1 << 9) | (1 << 10) | (1 << 8));
}

uint64_t syscall_dispatch(struct syscall_frame *f) {
    switch (f->rax) {
        case SYS_EXIT: {
            proc_kill(curr_thread->owner, (int)f->rdi);
            thread_exit();
            
            __builtin_unreachable();
        }

        case SYS_MMAP:
            return (uint64_t)sys_mmap(f->rdi, f->rsi, (int)f->rdx, (int)f->r10, (int)f->r8, (int64_t)f->r9);

        case SYS_MUNMAP:
            return (uint64_t)sys_munmap(f->rdi, f->rsi);

        case SYS_THREAD_CREATE:
            return (uint64_t)sys_thread_create(f->rdi, f->rsi, f->rdx, f->r10);

        case SYS_THREAD_EXIT: {
            thread_exit();

            __builtin_unreachable();
        }

        case SYS_SPAWN:
            return (uint64_t)sys_spawn((const char *)f->rdi, (char *const *)f->rsi, (char *const *)f->rdx);

        case SYS_WAIT:
            return (uint64_t)proc_wait((int64_t)f->rdi, (int *)f->rsi, (int)f->rdx);

        case SYS_SET_FS_BASE:
            return (uint64_t)sys_set_fs_base(f->rdi);

        case SYS_OPEN:
            return (uint64_t)sys_open((const char *)f->rdi, (uint32_t)f->rsi);

        case SYS_WRITE:
            return (uint64_t)sys_write((int)f->rdi, (const void *)f->rsi, (size_t)f->rdx);

        case SYS_READ:
            return (uint64_t)sys_read((int)f->rdi, (void *)f->rsi, (size_t)f->rdx);

        case SYS_SEEK:
            return (uint64_t)sys_seek((int)f->rdi, (int64_t)f->rsi, (int)f->rdx);

        case SYS_CLOSE:
            return (uint64_t)sys_close((int)f->rdi);

        case SYS_STAT:
            return (uint64_t)sys_stat((const char *)f->rdi, (struct kstat *)f->rsi);

        case SYS_FSTAT:
            return (uint64_t)sys_fstat((int)f->rdi, (struct kstat *)f->rsi);
        
        case SYS_IOCTL:
            return (uint64_t)sys_ioctl((int)f->rdi, (unsigned long)f->rsi, (void *)f->rdx);
        
        case SYS_CHDIR:
            return (uint64_t)sys_chdir((const char *)f->rdi);
        
        case SYS_GETCWD:
            return (uint64_t)sys_getcwd((char *)f->rdi, (size_t)f->rsi);
        
        case SYS_READDIR:
            return (uint64_t)sys_readdir((int)f->rdi, (struct kdirent *)f->rsi);

        case SYS_SLEEP: {
            thread_sleep(f->rdi);

            return 0;
        }

        case SYS_CLOCK_GET: {
            int clock_id = (int)f->rdi;

            if (clock_id == CLOCK_PROCESS_CPUTIME)
                return curr_thread->owner->cpu_ns + (tsc_ns() - curr_thread->run_start_ns);

            return (uint64_t)time_get_ns((int)f->rdi);
        }
        
        default: {
            serial_write("[E] userspace.c: syscall_dispatch() -> invalid syscall number\n");

            return (uint64_t)-1;
        }
    }
}