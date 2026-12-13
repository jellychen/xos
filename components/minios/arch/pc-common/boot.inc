/* Multiboot 1 starts both PC kernels in 32-bit protected mode. */
.section .multiboot, "a"
.balign 4
.Lheader:
    .long 0x1badb002, 0x00010000, -(0x1badb002 + 0x00010000)
    .long .Lheader, __image_start, __load_end, __image_end, _start

.section .text.boot, "ax"
.code32
.global _start
.type _start, @function
_start:
    cli
    cld
    cmp $0x2badb002, %eax
    jne .Lstop
    lgdt .Lgdt_descriptor
    ljmp $0x08, $.Lprotected

.Lprotected:
    mov $0x10, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %ss
    mov %ax, %fs
    mov %ax, %gs
    mov $__stack_top, %esp

    xor %eax, %eax
    mov $__bss_start, %edi
    mov $__bss_end, %ecx
    sub %edi, %ecx
    rep stosb

    enter_kernel_mode
    call MiniOSMain
.Lstop:
    cli
2:
    hlt
    jmp 2b

.global MiniOSWaitForInterrupt
.type MiniOSWaitForInterrupt, @function
MiniOSWaitForInterrupt:
    /* STI delays delivery until after the following instruction executes. */
    sti
    hlt
    cli
    ret

.macro foreground_irq vector, handler
.global \vector
.type \vector, @function
\vector:
#ifdef __x86_64__
    testb $3, 8(%rsp)
    jnz \vector\()User
    push %rbp
    mov %rsp, %rbp
    and $-16, %rsp
    call \handler
    mov %rbp, %rsp
    pop %rbp
    iretq
#else
    testb $3, 4(%esp)
    jnz \vector\()User
    push %ebp
    mov %esp, %ebp
    and $-16, %esp
    call \handler
    mov %ebp, %esp
    pop %ebp
    iret
#endif
.endm

foreground_irq MiniOSX86SerialVector, MiniOSPlatformInterrupt
foreground_irq MiniOSX86TimerVector, MiniOSX86TimerInterrupt

.global MiniOSX86FaultVector
.type MiniOSX86FaultVector, @function
MiniOSX86FaultVector:
    cli
    cld
#ifdef __x86_64__
    mov $__stack_top, %rsp
#else
    mov $__stack_top, %esp
#endif
    call MiniOSFault

.balign 8
.pushsection .data.pc-gdt, "aw"
.balign 8
.global MiniOSPcGdt
MiniOSPcGdt:
.Lgdt:
    .quad 0
    .quad 0x00cf9a000000ffff
    .quad 0x00cf92000000ffff
    .quad 0x00af9a000000ffff
    .quad 0x00cff2000000ffff
#ifdef __x86_64__
    .quad 0x00affa000000ffff
#else
    /* In the 32-bit port the code limit excludes all writable user pages. */
    .quad 0x00c0fa0000000407
#endif
.global MiniOSPcTssDescriptor
MiniOSPcTssDescriptor:
    .quad 0, 0
.Lgdt_end:
.popsection
.Lgdt_descriptor:
    .word .Lgdt_end - .Lgdt - 1
    .long .Lgdt
