/* Host-reference SysV x86-64 fibers. Switch uses upstream AArch64 assembly. */
.text
.globl gcrt_fiber_switch
.type gcrt_fiber_switch,@function
gcrt_fiber_switch:
    pushq %rbx
    pushq %rbp
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movq %rsp, (%rdi)
    movq %rsi, %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbp
    popq %rbx
    ret
.globl gcrt_fiber_start
.type gcrt_fiber_start,@function
gcrt_fiber_start:
    movq %r12, %rdi
    xorq %rbp, %rbp
    subq $8, %rsp
    call gcrt_fiber_main
    ud2
.globl gcrt_setjmp
.type gcrt_setjmp,@function
gcrt_setjmp:
    movq %rbx, 0(%rdi)
    movq %rbp, 8(%rdi)
    movq %r12, 16(%rdi)
    movq %r13, 24(%rdi)
    movq %r14, 32(%rdi)
    movq %r15, 40(%rdi)
    leaq 8(%rsp), %rax
    movq %rax, 48(%rdi)
    movq (%rsp), %rax
    movq %rax, 56(%rdi)
    xorl %eax, %eax
    ret
.globl gcrt_longjmp
.type gcrt_longjmp,@function
gcrt_longjmp:
    movq 0(%rdi), %rbx
    movq 8(%rdi), %rbp
    movq 16(%rdi), %r12
    movq 24(%rdi), %r13
    movq 32(%rdi), %r14
    movq 40(%rdi), %r15
    movq 48(%rdi), %rsp
    movl $1, %eax
    jmp *56(%rdi)
.section .note.GNU-stack,"",@progbits
