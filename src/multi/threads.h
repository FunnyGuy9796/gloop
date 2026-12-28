#ifndef THREADS_H
#define THREADS_H

#include <stdint.h>
#include <stdbool.h>
#include "kstack.h"
#include "../memory/gdt.h"
#include "../multi/spinlock.h"
#include "../fs/file.h"

#define TIMESLICE_TICKS 10
#define MAX_FDS 32
#define MAX_ARGS 32
#define WNOHANG 1
#define MAX_THREADS 64
#define MMAP_BASE 0x100000000000ULL

enum thread_state {
    THREAD_READY,
    THREAD_RUNNING,
    THREAD_BLOCKED,
    THREAD_DEAD
};

enum proc_state {
    PROC_ALIVE,
    PROC_DYING,
    PROC_ZOMBIE
};

struct waitq {
    char unused;
};

struct process {
    uint64_t pml4_phys;
    uint64_t pid;
    uint64_t user_rip;
    uint64_t user_rsp;
    uint64_t mmap_next;
    struct file *fds[MAX_FDS];
    spinlock_t fds_lock;
    char cwd[256];
    enum proc_state state;
    int exit_status;
    int *err;
    uint32_t nthreads;
    struct thread *threads;
    struct process *parent;
    struct process *children;
    struct process *sibling;
    uint64_t cpu_ns;
    spinlock_t as_lock;
};

typedef struct thread {
    uint64_t rsp;
    struct kstack stack;
    enum thread_state state;
    struct process *owner;
    uint64_t tid;
    char name[16];
    uint8_t fpu_raw[512 + 15];
    struct thread *prev, *next;
    uint32_t timeslice;
    uint64_t wake_tick;
    struct thread *proc_next;
    bool waiting_child;
    uint64_t user_rip, user_rsp, user_arg, user_fs;
    bool on_runq;
    uint64_t run_start_ns;
    struct waitq *waiting_on;
} thread_t;

struct runq {
    struct thread *head, *tail;
};

extern struct runq sleepq;
extern volatile uint64_t ticks;
extern struct process kernel_proc;
extern uint64_t init_pid;
extern struct process *init_proc;

static inline struct thread *current_thread(void) {
    struct thread *t;

    __asm__ volatile ("movq %%gs:%c1, %0" : "=r"(t) : "i"(__builtin_offsetof(struct cpu, curr_thread)));

    return t;
}

void scheduler_init(const struct kstack *boot_stack);
void scheduler_init_ap(struct thread *idle, const struct kstack *stack);
uint64_t sched_lock();
void sched_unlock(uint64_t irq);
void sched_unlock_new();
void thread_check_kill();
void thread_exit();
void thread_reap();
struct thread *thread_create(void (*entry)(void *), void *arg, const char *name, struct process *owner);
int64_t thread_create_user(struct process *owner, uint64_t rip, uint64_t rsp, uint64_t arg, uint64_t fs);
int thread_map_user_frame(struct process *proc, uint64_t virt, const void *src, size_t n, uint64_t flags);
void thread_sleep(uint64_t ms);
void runq_push(struct thread *t);
void runq_remove(struct thread *t);
void schedule();
bool runq_check();
void sleepq_push(struct thread *t);
void sleepq_remove(struct thread *t);
int waitq_sleep(struct waitq *q);
void waitq_wake_all(struct waitq *q);
struct process *proc_create(const void *image, size_t size, const char *name, char *const argv[], char *const envp[], int *err, uint64_t *pid_out);
void proc_kill(struct process *proc, int status);
int64_t proc_wait(int64_t pid, int *ustatus, int options);

#endif