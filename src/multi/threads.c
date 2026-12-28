#include <stddef.h>
#include "threads.h"
#include "../output/serial.h"
#include "../output/fbcon.h"
#include "../memory/pmm.h"
#include "../memory/paging.h"
#include "../memory/kheap.h"
#include "../input/idt.h"
#include "../input/lapic.h"
#include "../userspace/userspace.h"
#include "../userspace/elf.h"
#include "../devices/tsc.h"
#include "../devices/tty.h"
#include "../misc.h"
#include "../responses.h"
#include "../../third_party/mlibc/sysdeps/gloop/include/abi-bits/errno.h"

#define MSR_FS_BASE 0xc0000100

extern void switch_context(uint64_t *old_rsp, uint64_t new_rsp);
extern void thread_trampoline();

struct runq sleepq;
struct process kernel_proc;
uint64_t init_pid;
struct process *init_proc;

static uint64_t next_tid = 1;
static struct runq runq;
static struct thread boot_thread;
static struct thread *dead_list;
static uint16_t next_pid = 1;
static spinlock_t lock;

static inline void *fpu_area(struct thread *t) {
    return (void *)(((uintptr_t)t->fpu_raw + 15) & ~(uintptr_t)15);
}

static struct thread *thread_alloc(void (*entry)(void *), void *arg, const char *name, struct process *owner) {
    struct thread *t = kmalloc(sizeof(*t));
    
    if (!t)
        return NULL;

    memset(t, 0, sizeof(*t));

    uint8_t *fpu = fpu_area(t);
    *(uint16_t *)fpu = 0x037f;
    *(uint32_t *)(fpu + 24) = 0x1f80;

    if (kstack_alloc(&t->stack, 0) != 0) {
        kfree(t);

        return NULL;
    }

    uint64_t *sp = (uint64_t *)t->stack.top;    // must be 16-byte aligned

    *--sp = (uint64_t)thread_trampoline;        // consumed by `ret`
    *--sp = 0;                                  // rbp
    *--sp = 0;                                  // rbx
    *--sp = (uint64_t)entry;                    // r12
    *--sp = (uint64_t)arg;                      // r13
    *--sp = 0;                                  // r14
    *--sp = 0;                                  // r15
    t->rsp = (uint64_t)sp;

    t->state = THREAD_READY;
    t->owner = owner;
    t->timeslice = TIMESLICE_TICKS;
    t->run_start_ns = 0;

    strcpy(t->name, name);

    return t;
}

static int64_t thread_publish(struct thread *t) {
    struct process *owner = t->owner;
    uint64_t flags = sched_lock();

    if (owner != &kernel_proc && (owner->state != PROC_ALIVE || owner->nthreads >= MAX_THREADS)) {
        sched_unlock(flags);
        kstack_free(&t->stack);
        kfree(t);

        return -EAGAIN;
    }

    int64_t tid = next_tid++;

    t->tid = tid;
    t->proc_next = owner->threads;
    owner->threads = t;
    owner->nthreads++;

    runq_push(t);
    sched_unlock(flags);

    return tid;
}

static void proc_unlink_thread(struct thread *t) {
    struct thread **pp = &t->owner->threads;

    while (*pp && *pp != t)
        pp = &(*pp)->proc_next;

    if (*pp)
        *pp = t->proc_next;

    t->owner->nthreads--;
}

static void wake_waiters(struct process *p) {
    for (struct thread *t = p->threads; t; t = t->proc_next) {
        if (t->state == THREAD_BLOCKED && t->waiting_child) {
            t->waiting_child = false;
            sleepq_remove(t);
            runq_push(t);
        }
    }
}

static void reparent_children(struct process *p) {
    if (!init_proc)
        return;

    while (p->children) {
        struct process *c = p->children;

        p->children = c->sibling;
        c->parent = init_proc;
        c->sibling = init_proc->children;
        init_proc->children = c;
    }

    wake_waiters(init_proc);
}

static void child_unlink(struct process *c) {
    struct process **pp = &c->parent->children;

    while (*pp && *pp != c)
        pp = &(*pp)->sibling;

    if (*pp)
        *pp = c->sibling;
}

static void proc_destroy(struct process *p) {
    __asm__ volatile ("mov %0, %%cr3" :: "r"(kernel_pml4_phys) : "memory");

    paging_aspace_destroy(p->pml4_phys);
    
    p->pml4_phys = 0;

    uint64_t flags = sched_lock();

    reparent_children(p);

    if (p->parent == &kernel_proc) {
        child_unlink(p);
        sched_unlock(flags);
        kfree(p);

        return;
    }

    p->state = PROC_ZOMBIE;

    wake_waiters(p->parent);
    sched_unlock(flags);
}

uint64_t sched_lock() {
    uint64_t irq = irq_save();

    spin_lock(&lock);

    return irq;
}

void sched_unlock(uint64_t irq) {
    spin_unlock(&lock);
    irq_restore(irq);
}

void sched_unlock_new() {
    spin_unlock(&lock);
}

void thread_check_kill() {
    if (__atomic_load_n(&current_thread()->owner->state, __ATOMIC_ACQUIRE) != PROC_ALIVE)
        thread_exit();
}

void thread_exit() {
    sched_lock();

    this_cpu()->curr_thread->state = THREAD_DEAD;
    this_cpu()->curr_thread->next = dead_list;
    dead_list = this_cpu()->curr_thread;

    schedule();

    for (;;)
        __asm__ volatile ("hlt");
}

void thread_reap() {
    uint64_t flags = sched_lock();
    struct thread *list = dead_list;

    dead_list = NULL;

    sched_unlock(flags);

    while (list) {
        struct thread *t = list;
        struct process *p = t->owner;

        list = t->next;

        flags = sched_lock();

        proc_unlink_thread(t);

        bool last = p != &kernel_proc && p->nthreads == 0;

        sched_unlock(flags);

        kstack_free(&t->stack);
        kfree(t);

        if (last)
            proc_destroy(p);
    }
}

void scheduler_init(const struct kstack *boot_stack) {
    kernel_proc.pid = 0;
    kernel_proc.pml4_phys = kernel_pml4_phys;

    boot_thread.stack = *boot_stack;
    boot_thread.state = THREAD_RUNNING;
    boot_thread.tid = 0;
    boot_thread.owner = &kernel_proc;
    boot_thread.timeslice = TIMESLICE_TICKS;

    strcpy(boot_thread.name, "boot");

    this_cpu()->curr_thread = &boot_thread;
    this_cpu()->idle_thread = &boot_thread;
}

void scheduler_init_ap(struct thread *idle, const struct kstack *stack) {
    idle->stack = *stack;
    idle->state = THREAD_RUNNING;
    idle->owner = &kernel_proc;
    idle->timeslice = TIMESLICE_TICKS;
 
    strcpy(idle->name, "idle");
 
    this_cpu()->curr_thread = idle;
    this_cpu()->idle_thread = idle;
}

struct thread *thread_create(void (*entry)(void *), void *arg, const char *name, struct process *owner) {
    struct thread *t = thread_alloc(entry, arg, name, owner);

    if (!t || thread_publish(t) < 0)
        return NULL;

    return t;
}

void thread_sleep(uint64_t ms) {
    uint64_t n = (ms * TIMER_HZ + 999) / 1000;
    uint64_t flags = sched_lock();
    struct thread *t = current_thread();

    if (t->owner->state == PROC_ALIVE) {
        t->wake_tick = ticks + n;

        sleepq_push(t);
        schedule();
    }
 
    sched_unlock(flags);
}

void runq_push(struct thread *t) {
    if (t->on_runq)
        return;

    t->state = THREAD_READY;
    t->next = NULL;
    t->prev = runq.tail;
    t->on_runq = true;

    if (runq.tail)
        runq.tail->next = t;
    else
        runq.head = t;

    runq.tail = t;
}

struct thread *runq_pick() {
    struct thread *t = runq.head;

    if (!t)
        return this_cpu()->idle_thread;

    runq.head = t->next;

    if (runq.head)
        runq.head->prev = NULL;
    else
        runq.tail = NULL;

    t->next = t->prev = NULL;
    t->on_runq = false;

    return t;
}

void runq_remove(struct thread *t) {
    if (!t->on_runq)
        return;

    if (t->prev)
        t->prev->next = t->next;
    else
        runq.head = t->next;

    if (t->next)
        t->next->prev = t->prev;
    else
        runq.tail = t->prev;

    t->next = t->prev = NULL;
    t->on_runq = false;
}

void schedule() {
    struct thread *old = this_cpu()->curr_thread;

    if (old->state == THREAD_RUNNING && old != this_cpu()->idle_thread)
        runq_push(old);
    
    struct thread *next = runq_pick();

    if (next == old) {
        old->state = THREAD_RUNNING;
        old->timeslice = TIMESLICE_TICKS;

        return;
    }

    next->state = THREAD_RUNNING;
    next->timeslice = TIMESLICE_TICKS;

    uint64_t now = tsc_ns();

    __atomic_fetch_add(&old->owner->cpu_ns, now - old->run_start_ns, __ATOMIC_RELAXED);
    
    next->run_start_ns = now;

    if (next->owner->pml4_phys != old->owner->pml4_phys)
        __asm__ volatile ("mov %0, %%cr3" :: "r"(next->owner->pml4_phys) : "memory");

    this_cpu()->curr_thread = next;

    tss_set_kernel_stack(next->stack.top);

    this_cpu()->kernel_rsp = next->stack.top;

    if (next->user_fs != old->user_fs)
        wrmsr(MSR_FS_BASE, next->user_fs);
    
    __asm__ volatile ("fxsave64 (%0)" :: "r"(fpu_area(old)) : "memory");
    __asm__ volatile ("fxrstor64 (%0)" :: "r"(fpu_area(next)) : "memory");

    switch_context(&old->rsp, next->rsp);
}

bool runq_check() {
    return runq.head;
}

void sleepq_push(struct thread *t) {
    t->state = THREAD_BLOCKED;
    t->next = NULL;
    t->prev = sleepq.tail;

    if (sleepq.tail)
        sleepq.tail->next = t;
    else
        sleepq.head = t;

    sleepq.tail = t;
}

void sleepq_remove(struct thread *t) {
    if (t->prev)
        t->prev->next = t->next;
    else
        sleepq.head = t->next;

    if (t->next)
        t->next->prev = t->prev;
    else
        sleepq.tail = t->prev;

    t->next = t->prev = NULL;
    t->state = THREAD_READY;
}

int waitq_sleep(struct waitq *q) {
    struct thread *t = current_thread();
 
    if (t->owner->state != PROC_ALIVE)
        return -EINTR;
 
    t->waiting_on = q;
    t->wake_tick = UINT64_MAX;
 
    sleepq_push(t);
    schedule();
 
    t->waiting_on = NULL;
 
    return 0;
}

void waitq_wake_all(struct waitq *q) {
    uint64_t flags = sched_lock();

    for (struct thread *t = sleepq.head, *next; t; t = next) {
        next = t->next;

        if (t->waiting_on == q) {
            t->waiting_on = NULL;

            sleepq_remove(t);
            runq_push(t);
        }
    }

    sched_unlock(flags);
}

extern void enter_user(uint64_t rip, uint64_t rsp, uint64_t arg);

static void user_entry(void *arg) {
    (void)arg;

    struct process *proc = current_thread()->owner;

    enter_user(proc->user_rip, proc->user_rsp, 0);
}

static void user_thread_entry(void *arg) {
    (void)arg;

    enter_user(current_thread()->user_rip, current_thread()->user_rsp, current_thread()->user_arg);
}

int64_t thread_create_user(struct process *owner, uint64_t rip, uint64_t rsp, uint64_t arg, uint64_t fs) {
    if (owner->nthreads >= MAX_THREADS)
        return -EAGAIN;

    struct thread *t = thread_alloc(user_thread_entry, NULL, "user", owner);

    if (!t)
        return -ENOMEM;

    t->user_rip = rip;
    t->user_rsp = rsp;
    t->user_arg = arg;
    t->user_fs  = fs;

    return thread_publish(t);
}

int thread_map_user_frame(struct process *proc, uint64_t virt, const void *src, size_t n, uint64_t flags) {
    uint64_t phys = pmm_alloc(FRAME_USER, proc->pid);

    if (!phys)
        return -1;
    
    uint8_t *k = (uint8_t *)(phys + responses.hhdm->offset);

    memset(k, 0, PAGE_SIZE);

    if (src && n)
        memcpy(k, src, n);
    
    if (paging_map_user(proc->pml4_phys, virt, phys, flags) != 0) {
        pmm_free(phys);

        return -1;
    }

    return 0;
}

static int load_elf(struct process *proc, const uint8_t *img, size_t size) {
    Elf64_Ehdr eh;

    if (size < sizeof(eh))
        return -1;

    memcpy(&eh, img, sizeof(eh));

    if (memcmp(eh.e_ident, "\x7f" "ELF", 4) != 0 || eh.e_ident[4] != 2 || eh.e_ident[5] != 1 || eh.e_type != 2 || eh.e_machine != 62 ||
        eh.e_phentsize != sizeof(Elf64_Phdr) || eh.e_phoff > size || eh.e_phnum > (size - eh.e_phoff) / sizeof(Elf64_Phdr))
        return -ENOEXEC;

    uint64_t limit = USER_STACK_TOP - (USER_STACK_PAGES + 1) * (uint64_t)PAGE_SIZE;
    uint64_t prev_end = PAGE_SIZE;

    for (size_t i = 0; i < eh.e_phnum; i++) {
        Elf64_Phdr ph;

        memcpy(&ph, img + eh.e_phoff + i * sizeof(ph), sizeof(ph));

        if (ph.p_type != PT_LOAD || ph.p_memsz == 0)
            continue;

        uint64_t delta = ph.p_vaddr % PAGE_SIZE;
        uint64_t start = ph.p_vaddr - delta;

        if (ph.p_offset % PAGE_SIZE != delta || start < prev_end || ph.p_vaddr >= limit ||
            ph.p_memsz > limit - ph.p_vaddr || ph.p_filesz > ph.p_memsz ||
            ph.p_offset > size || ph.p_filesz > size - ph.p_offset)
            return -ENOEXEC;

        uint64_t flags = PTE_USER;

        if (ph.p_flags & PF_W)
            flags |= PTE_WRITE;

        if (!(ph.p_flags & PF_X))
            flags |= PTE_NX;

        uint64_t file_start = ph.p_offset - delta;
        uint64_t filesz = ph.p_filesz + delta;
        uint64_t memsz = ph.p_memsz + delta;

        for (uint64_t off = 0; off < memsz; off += PAGE_SIZE) {
            const uint8_t *src = NULL;
            size_t n = 0;

            if (off < filesz) {
                src = img + file_start + off;
                n = filesz - off < PAGE_SIZE ? filesz - off : PAGE_SIZE;
            }

            if (thread_map_user_frame(proc, start + off, src, n, flags) != 0)
                return -ENOMEM;
        }

        prev_end = (ph.p_vaddr + ph.p_memsz + PAGE_SIZE - 1) & ~(uint64_t)(PAGE_SIZE - 1);
    }

    if (eh.e_entry >= limit)
        return -1;

    proc->user_rip = eh.e_entry;

    return 0;
}

static int push_strings(uint8_t *page, size_t *top, char *const src[], uint64_t *uptrs, size_t *count) {
    size_t i = 0;

    for (; src && src[i]; i++) {
        if (i == MAX_ARGS)
            return -E2BIG;

        size_t len = strlen(src[i]) + 1;

        if (len > *top)
            return -E2BIG;

        *top -= len;

        memcpy(page + *top, src[i], len);

        uptrs[i] = USER_STACK_TOP - PAGE_SIZE + *top;
    }

    *count = i;

    return 0;
}

static int build_user_stack(uint8_t *page, char *const argv[], char *const envp[], uint64_t *user_rsp) {
    uint64_t uargv[MAX_ARGS], uenvp[MAX_ARGS];
    size_t argc, envc, top = PAGE_SIZE;

    if (push_strings(page, &top, argv, uargv, &argc) != 0 || push_strings(page, &top, envp, uenvp, &envc) != 0)
        return -E2BIG;

    size_t words = 1 + (argc + 1) + (envc + 1) + 2;

    if (words * 8 > top)
        return -E2BIG;

    top = (top - words * 8) & ~(size_t)15;

    uint64_t *w = (uint64_t *)(page + top);

    *w++ = argc;

    for (size_t i = 0; i < argc; i++)
        *w++ = uargv[i];

    *w++ = 0;

    for (size_t i = 0; i < envc; i++)
        *w++ = uenvp[i];

    *w++ = 0;
    *w++ = 0;
    *w++ = 0;

    *user_rsp = USER_STACK_TOP - PAGE_SIZE + top;

    return 0;
}

static int setup_user_stack(struct process *proc, char *const argv[], char *const envp[]) {
    for (int i = 1; i <= USER_STACK_PAGES; i++) {
        uint64_t phys = pmm_alloc(FRAME_USER, proc->pid);

        if (!phys)
            return -ENOMEM;

        uint8_t *page = (uint8_t *)(phys + responses.hhdm->offset);

        memset(page, 0, PAGE_SIZE);

        if ((i == 1 && build_user_stack(page, argv, envp, &proc->user_rsp) != 0) ||
            paging_map_user(proc->pml4_phys, USER_STACK_TOP - (uint64_t)i * PAGE_SIZE, phys, PTE_USER | PTE_WRITE | PTE_NX) != 0) {
            pmm_free(phys);

            return -ENOMEM;
        }
    }

    return 0;
}

struct process *proc_create(const void *image, size_t size, const char *name, char *const argv[], char *const envp[], int *err, uint64_t *pid_out) {
    struct process *proc = kmalloc(sizeof(*proc));
    int rc = -ENOMEM;

    if (!proc)
        return NULL;
    
    memset(proc, 0, sizeof(*proc));
    
    proc->pid = next_pid++;
    proc->mmap_next = MMAP_BASE;
    proc->pml4_phys = paging_aspace_create(proc->pid);
    proc->err = err;
    proc->cpu_ns = 0;

    if (!proc->pml4_phys)
        goto fail_proc;

    if ((rc = load_elf(proc, image, size)) != 0)
        goto fail_aspace;

    if ((rc = setup_user_stack(proc, argv, envp)) != 0)
        goto fail_aspace;
    
    rc = -ENOMEM;
    
    proc->parent = current_thread()->owner;

    if (proc->parent == &kernel_proc) {
        struct file *con;

        if (file_open("1:/tty", O_RDWR, &con) != 0)
            goto fail_aspace;

        proc->fds[0] = proc->fds[1] = proc->fds[2] = con;
        
        strcpy(proc->cwd, "0:/");

        file_ref(con);
        file_ref(con);
    } else {
        spin_lock(&proc->parent->fds_lock);

        for (int i = 0; i < 3; i++) {
            if (proc->parent->fds[i]) {
                proc->fds[i] = proc->parent->fds[i];
                
                file_ref(proc->parent->fds[i]);
            }
        }

        strcpy(proc->cwd, current_thread()->owner->cwd);

        spin_unlock(&proc->parent->fds_lock);
    }

    uint64_t flags = sched_lock();

    proc->sibling = proc->parent->children;
    proc->parent->children = proc;

    sched_unlock(flags);

    if (pid_out)
        *pid_out = proc->pid;

    if (!thread_create(user_entry, NULL, name, proc)) {
        flags = sched_lock();

        child_unlink(proc);
        sched_unlock(flags);

        goto fail_aspace;
    }
    
    return proc;

fail_aspace:
    if (err)
        *err = rc;
    
    paging_aspace_destroy(proc->pml4_phys);

    for (int i = 0; i < MAX_FDS; i++) {
        spin_lock(&proc->fds_lock);

        struct file *f = proc->fds[i];

        proc->fds[i] = NULL;

        spin_unlock(&proc->fds_lock);
        
        if (f)
            file_put(f);
    }

fail_proc:
    kfree(proc);

    return NULL;
}

void proc_kill(struct process *proc, int status) {
    if (proc == &kernel_proc)
        return;
    
    if (proc->pid == init_pid)
        panic("init exited");

    uint64_t flags = sched_lock();

    if (proc->state != PROC_ALIVE) {
        sched_unlock(flags);

        return;
    }

    proc->state = PROC_DYING;
    proc->exit_status = status;

    bool release_graphics = proc == graphics_owner;

    if (release_graphics)
        graphics_owner = NULL;

    bool killing_self = false;

    for (struct thread *t = proc->threads; t; t = t->proc_next) {
        if (t == current_thread()) {
            killing_self = true;

            continue;
        }

        switch (t->state) {
            case THREAD_READY: {
                runq_remove(t);

                break;
            }

            case THREAD_BLOCKED: {
                kbd_cancel_wait(t);
                sleepq_remove(t);

                break;
            }

            default:
                continue;
        }

        t->state = THREAD_DEAD;
        t->next = dead_list;
        dead_list = t;
    }

    sched_unlock(flags);

    if (release_graphics)
        fbcon_set_graphics(false);

    for (int i = 0; i < MAX_FDS; i++) {
        spin_lock(&proc->fds_lock);

        struct file *f = proc->fds[i];

        proc->fds[i] = NULL;

        spin_unlock(&proc->fds_lock);

        if (f)
            file_put(f);
    }

    if (killing_self)
        thread_exit();
}

int64_t proc_wait(int64_t pid, int *ustatus, int options) {
    struct process *me = current_thread()->owner;

    if (pid == 0 || pid < -1)
        return -EINVAL;
    
    if (ustatus && !paging_user_range_ok(me->pml4_phys, (uint64_t)ustatus, sizeof(int), 1))
        return -EFAULT;
    
    for (;;) {
        uint64_t flags = sched_lock();
        struct process *zombie = NULL;
        bool have_children = false;

        for (struct process *c = me->children; c; c = c->sibling) {
            if (pid > 0 && c->pid != (uint64_t)pid)
                continue;
            
            have_children = true;

            if (c->state == PROC_ZOMBIE) {
                zombie = c;

                break;
            }
        }

        if (zombie) {
            child_unlink(zombie);
            sched_unlock(flags);

            int64_t cpid = zombie->pid;

            if (ustatus && copy_to_user(ustatus, &zombie->exit_status, sizeof(int)) != 0)
                cpid = -EFAULT;
            
            kfree(zombie);

            return cpid;
        }

        if (!have_children) {
            sched_unlock(flags);

            return -ECHILD;
        }

        if (options & WNOHANG) {
            sched_unlock(flags);

            return 0;
        }

        current_thread()->waiting_child = true;
        current_thread()->wake_tick = UINT64_MAX;

        sleepq_push(current_thread());
        schedule();
        sched_unlock(flags);
    }
}