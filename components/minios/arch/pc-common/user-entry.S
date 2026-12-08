/* PC user return, interrupt and syscall shims. All entry paths run with IF masked. */
.section .text, "ax"

.global MiniOSEnterForeground
.type MiniOSEnterForeground, @function
MiniOSEnterForeground:
#ifdef __x86_64__
    push %rbp
    push %rbx
    push %r12
    push %r13
    push %r14
    push %r15
    mov %rsp, .Lkernel_stack(%rip)
    mov %cr0, %rax
    or $8, %rax
    mov %rax, %cr0
    /* Provide the entry function's synthetic return-address slot. */
    sub $8, %rsi
    pushq $0x23
    push %rsi
    pushq $0x202
    pushq $0x2b
    push %rdi
    xor %eax, %eax
    xor %ebx, %ebx
    xor %ecx, %ecx
    xor %edx, %edx
    xor %edi, %edi
    xor %esi, %esi
    xor %ebp, %ebp
    xor %r8d, %r8d
    xor %r9d, %r9d
    xor %r10d, %r10d
    xor %r11d, %r11d
    xor %r12d, %r12d
    xor %r13d, %r13d
    xor %r14d, %r14d
    xor %r15d, %r15d
    iretq
#else
    push %ebp
    push %ebx
    push %esi
    push %edi
    mov %esp, .Lkernel_stack
    mov 20(%esp), %ecx
    mov 24(%esp), %edx
    mov %cr0, %eax
    or $8, %eax
    mov %eax, %cr0
    sub $4, %edx
    pushl $0x23
    push %edx
    pushl $0x202
    pushl $0x2b
    push %ecx
    mov $0x23, %ax
    mov %ax, %ds
    mov %ax, %es
    xor %eax, %eax
    mov %ax, %fs
    mov %ax, %gs
    xor %ebx, %ebx
    xor %ecx, %ecx
    xor %edx, %edx
    xor %edi, %edi
    xor %esi, %esi
    xor %ebp, %ebp
    iret
#endif

.global MiniOSLeaveForeground
.type MiniOSLeaveForeground, @function
MiniOSLeaveForeground:
#ifdef __x86_64__
    mov %edi, %eax
#else
    mov 4(%esp), %eax
#endif
.Lleave:
    cli
    cld
    clts
#ifdef __x86_64__
    mov .Lkernel_stack(%rip), %rsp
    pop %r15
    pop %r14
    pop %r13
    pop %r12
    pop %rbx
    pop %rbp
#else
    mov $0x10, %dx
    mov %dx, %ds
    mov %dx, %es
    mov %dx, %fs
    mov %dx, %gs
    mov .Lkernel_stack, %esp
    pop %edi
    pop %esi
    pop %ebx
    pop %ebp
#endif
    ret

/* CPU exceptions are bound to the correct frame shape by the kernel IDT. */
.global MiniOSPcFaultError
MiniOSPcFaultError:
#ifdef __x86_64__
    testb $3, 16(%rsp)
#else
    testb $3, 8(%esp)
#endif
    jmp .Lfault

.global MiniOSPcFaultNoError
MiniOSPcFaultNoError:
#ifdef __x86_64__
    testb $3, 8(%rsp)
#else
    testb $3, 4(%esp)
#endif
.Lfault:
    jz MiniOSX86FaultVector
    mov $139, %eax
    jmp .Lleave

.macro save_user
    cld
#ifdef __x86_64__
    push %rax
    push %rcx
    push %rdx
    push %rsi
    push %rdi
    push %r8
    push %r9
    push %r10
    push %r11
    push %r12
    mov %rsp, %r12
    and $-16, %rsp
#else
    pushal
    push %ds
    push %es
    mov $0x10, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %esp, %ebp
    and $-16, %esp
#endif
.endm

.macro restore_user
#ifdef __x86_64__
    mov %r12, %rsp
    pop %r12
    pop %r11
    pop %r10
    pop %r9
    pop %r8
    pop %rdi
    pop %rsi
    pop %rdx
    pop %rcx
    pop %rax
    iretq
#else
    mov %ebp, %esp
    pop %es
    pop %ds
    popal
    iret
#endif
.endm

.global MiniOSPcUserVector
MiniOSPcUserVector:
    save_user
#ifdef __x86_64__
    mov %rdx, %rcx
    mov %rsi, %rdx
    mov %rdi, %rsi
    mov %rax, %rdi
    call MiniOSForegroundSyscall
    mov %rax, 72(%r12)
#else
    push 28(%ebp)
    push 32(%ebp)
    push 24(%ebp)
    push 36(%ebp)
    call MiniOSForegroundSyscall
    mov %eax, 36(%ebp)
#endif
    restore_user

.global MiniOSX86SerialVectorUser
MiniOSX86SerialVectorUser:
    save_user
    call MiniOSPlatformInterrupt
    restore_user

.global MiniOSX86TimerVectorUser
MiniOSX86TimerVectorUser:
    save_user
    call MiniOSPcCompleteTimer
    test %al, %al
    jz .Lresume
    mov $124, %eax
    jmp .Lleave
.Lresume:
    restore_user

.section .bss.pc-user, "aw", @nobits
.balign 8
.Lkernel_stack:
    .skip 8
