.globl syscall_entry

.text

syscall_entry:
    swapgs
    
    movq %rsp, %gs:16
    movq %gs:8, %rsp

    pushq %gs:16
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

    swapgs
    
    sysretq