.globl syscall_entry

.text

syscall_entry:
    movq %rsp, syscall_user_rsp(%rip)
    movq syscall_kernel_rsp(%rip), %rsp

    pushq syscall_user_rsp(%rip)
    pushq %r11
    pushq %rcx

    pushq %rax
    pushq %rdi
    pushq %rsi
    pushq %rdx
    pushq %r10
    pushq %r8
    pushq %r9

    movq %rsp, %rdi
    call syscall_dispatch

    popq %r9
    popq %r8
    popq %r10
    popq %rdx
    popq %rsi
    popq %rdi

    addq $8, %rsp

    popq %rcx
    popq %r11
    popq %rsp

    sysretq