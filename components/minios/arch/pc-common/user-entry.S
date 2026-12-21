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
    /* Match Initialize() on i386. Keep argc, argv and envp in the cleared stack page. */
    sub $20, %edx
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
/* A faulting context never resumes. Its first slot carries the fault address. */
.macro fault_address
#ifdef __x86_64__
    mov %cr2, %rdx
#else
    mov %cr2, %edx
#endif
.endm

.global MiniOSPcPageFault
MiniOSPcPageFault:
    fault_address
    jmp .Lerror_code
.global MiniOSPcFaultError
MiniOSPcFaultError:
    xor %edx, %edx
.Lerror_code:
#ifdef __x86_64__
    testb $3, 16(%rsp)
#else
    testb $3, 8(%esp)
#endif
    jz MiniOSX86FaultVector
#ifdef __x86_64__
    add $8, %rsp
#else
    add $4, %esp
#endif
    jmp .Luser_fault

.global MiniOSPcFaultNoError
MiniOSPcFaultNoError:
    xor %edx, %edx
#ifdef __x86_64__
    testb $3, 8(%rsp)
#else
    testb $3, 4(%esp)
#endif
.Lfault:
    jz MiniOSX86FaultVector
    jmp .Luser_fault

.macro save_user
    cld
#ifdef __x86_64__
    push %rbx
    push %rbp
    push %r13
    push %r14
    push %r15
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
    push %fs
    push %gs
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
    pop %r15
    pop %r14
    pop %r13
    pop %rbp
    pop %rbx
    iretq
#else
    mov %ebp, %esp
    pop %es
    pop %ds
    popal
    pop %gs
    pop %fs
    iret
#endif
.endm

.macro schedule tick
#ifdef __x86_64__
    mov %r12, %rdi
    mov $\tick, %esi
#else
    sub $8, %esp
    push $\tick
    push %ebp
#endif
    call MiniOSForegroundGate
.endm

.Luser_fault:
    save_user
#ifdef __x86_64__
    mov %rdx, (%r12)
#else
    mov %edx, (%ebp)
#endif
    schedule 2
    restore_user

.global MiniOSPcUserVector
MiniOSPcUserVector:
    save_user
    schedule 0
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
    schedule 1
.Lresume:
    restore_user

.section .bss.pc-user, "aw", @nobits
.balign 8
.Lkernel_stack:
    .skip 8

/* The reset vector is copied to physical 0x8000. Jump back to the kernel
 * identity mapping as soon as the bootstrap GDT is active. */
.section .text, "ax"
.code16
.global MiniOSPcReset
MiniOSPcReset:
    cli
    cld
    mov %cs, %ax
    mov %ax, %ds
    lgdtl (.Lap_gdtr - MiniOSPcReset)
    mov %cr0, %eax
    or $1, %eax
    mov %eax, %cr0
    ljmpl $8, $.Lap_protected
.Lap_gdtr:
    .word 63
    .long MiniOSPcGdt
.global MiniOSPcResetEnd
MiniOSPcResetEnd:
.code32
.Lap_protected:
    mov $0x10, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %ss
    mov %ax, %fs
    mov %ax, %gs
    mov MiniOSPcBootCr4, %eax
    mov %eax, %cr4
    test $32, %eax
    jz 1f
    mov $0xc0000080, %ecx
    rdmsr
#ifdef __x86_64__
    or $0x900, %eax
#else
    or $0x800, %eax
#endif
    wrmsr
1:
    mov MiniOSPcBootCr3, %eax
    mov %eax, %cr3
    mov %cr0, %eax
    or $0x80010008, %eax
    mov %eax, %cr0
#ifdef __x86_64__
    ljmpl $0x18, $.Lap_long
.code64
.Lap_long:
    mov MiniOSPcBootStack(%rip), %rsp
#else
    mov MiniOSPcBootStack, %esp
#endif
    call MiniOSPcWorker
    ud2

/* Each private 512-byte trap area holds the suspended C stack at its base.
 * The CPU builds the interrupt frame downwards from the opposite end. */
.global MiniOSPcSlice
MiniOSPcSlice:
#ifdef __x86_64__
    push %rbp
    push %rbx
    push %r12
    push %r13
    push %r14
    push %r15
    push %rdi
    mov %rsp, (%rsi)
    mov %rdi, %r12
#else
    push %ebp
    push %ebx
    push %esi
    push %edi
    mov 20(%esp), %ebp
    mov 24(%esp), %eax
    push %ebp
    mov %esp, (%eax)
#endif
    restore_user

.global MiniOSPcWorkerCall
MiniOSPcWorkerCall:
    save_user
    xor %eax, %eax
    jmp .Lap_save

.global MiniOSPcWorkerTimer
MiniOSPcWorkerTimer:
#ifdef __x86_64__
    testb $3, 8(%rsp)
#else
    testb $3, 4(%esp)
#endif
    jz MiniOSPcWorkerWake
    save_user
    movl $0, 0xa000b0
    mov $1, %eax
.Lap_save:
#ifdef __x86_64__
    mov %r12, %rsi
    and $-512, %rsp
    mov (%rsp), %rsp
    pop %rdi
    mov $20, %ecx
    rep movsq
#else
    mov %ebp, %esi
    and $-512, %esp
    mov (%esp), %esp
    pop %edi
    mov $17, %ecx
    rep movsl
#endif
    jmp .Lap_return

.global MiniOSPcWorkerPageFault
MiniOSPcWorkerPageFault:
    fault_address
    jmp .Lworker_report
.global MiniOSPcWorkerFault
MiniOSPcWorkerFault:
    xor %edx, %edx
.Lworker_report:
    cld
#ifdef __x86_64__
    and $-512, %rsp
    mov (%rsp), %rsp
    pop %rdi
    mov %rdx, (%rdi)
#else
    mov $0x10, %ax
    mov %ax, %ds
    mov %ax, %es
    and $-512, %esp
    mov (%esp), %esp
    pop %edi
    mov %edx, (%edi)
#endif
    mov $2, %eax
.Lap_return:
#ifdef __x86_64__
    pop %r15
    pop %r14
    pop %r13
    pop %r12
    pop %rbx
    pop %rbp
#else
    pop %edi
    pop %esi
    pop %ebx
    pop %ebp
#endif
    ret

.global MiniOSPcWorkerWake
MiniOSPcWorkerWake:
#ifdef __x86_64__
    movl $0, 0xa000b0
#else
    push %ds
    push %eax
    mov $0x10, %ax
    mov %ax, %ds
    movl $0, 0xa000b0
    pop %eax
    pop %ds
#endif
.global MiniOSPcSpurious
MiniOSPcSpurious:
#ifdef __x86_64__
    iretq
#else
    iret
#endif
