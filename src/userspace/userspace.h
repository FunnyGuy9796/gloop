#ifndef USERSPACE_H
#define USERSPACE_H

#define USER_BASE 0x0000000000400000ULL
#define USER_STACK_TOP 0x00007fffffff0000ULL
#define USER_STACK_PAGES 8
#define USER_SPACE_END 0x0000800000000000ULL

#define PROT_NONE 0x0
#define PROT_READ 0x1
#define PROT_WRITE 0x2
#define PROT_EXEC 0x4

#define MAP_SHARED 0x01
#define MAP_PRIVATE 0x02
#define MAP_FIXED 0x10
#define MAP_ANONYMOUS 0x20
#define MAP_FAILED ((void *)-1) 

struct syscall_frame {
    uint64_t r9, r8, r10, rdx, rsi, rdi, rax;
    uint64_t rip, rflags, rsp;
};

extern uint64_t syscall_kernel_rsp;
extern uint64_t syscall_user_rsp;

int copy_from_user(void *dst, const void *usrc, uint64_t len);
int copy_to_user(void *udst, const void *src, uint64_t len);
void syscall_init();

#endif