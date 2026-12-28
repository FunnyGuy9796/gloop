.macro ISR_NOERR n
isr_stub_\n:
    pushq $0
    pushq $\n
    jmp isr_common
.pushsection .rodata
    .quad isr_stub_\n
.popsection
.endm

.macro ISR_ERR n
isr_stub_\n:
    pushq $\n
    jmp isr_common
.pushsection .rodata
    .quad isr_stub_\n
.popsection
.endm

.section .rodata
.global isr_stub_table
isr_stub_table:

.text
ISR_NOERR 0
ISR_NOERR 1
ISR_NOERR 2
ISR_NOERR 3
ISR_NOERR 4
ISR_NOERR 5
ISR_NOERR 6
ISR_NOERR 7
ISR_ERR 8
ISR_NOERR 9
ISR_ERR 10
ISR_ERR 11
ISR_ERR 12
ISR_ERR 13
ISR_ERR 14
ISR_NOERR 15
ISR_NOERR 16
ISR_ERR 17
ISR_NOERR 18
ISR_NOERR 19
ISR_NOERR 20
ISR_ERR 21
ISR_NOERR 22
ISR_NOERR 23
ISR_NOERR 24
ISR_NOERR 25
ISR_NOERR 26
ISR_NOERR 27
ISR_NOERR 28
ISR_ERR 29
ISR_ERR 30
ISR_NOERR 31

.set vec, 32
.rept 224
1:
    pushq $0
    pushq $vec
    jmp isr_common
.pushsection .rodata
    .quad 1b
.popsection
.set vec, vec + 1
.endr

isr_common:
    testb $3, 24(%rsp)
    jz 1f

    swapgs

1:
    pushq %rax
    pushq %rcx
    pushq %rdx
    pushq %rbx
    pushq %rbp
    pushq %rsi
    pushq %rdi
    pushq %r8
    pushq %r9
    pushq %r10
    pushq %r11
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15

    movq %rsp, %rdi

    cld
    
    call interrupt_handler

    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %r11
    popq %r10
    popq %r9
    popq %r8
    popq %rdi
    popq %rsi
    popq %rbp
    popq %rbx
    popq %rdx
    popq %rcx
    popq %rax

    testb $3, 24(%rsp)
    jz 2f

    swapgs
    
2:
    addq $16, %rsp
    
    iretq