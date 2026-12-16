/* ARMv6/ARMv7 entry, SVC and exception paths. Exception handlers are always A32. */
.syntax unified
.arm
.section .text, "ax"

.global MiniOSEnterForeground
.type MiniOSEnterForeground, %function
MiniOSEnterForeground:
    push {r4-r12, lr}
    ldr r2, =MiniOSArmSavedForegroundStack
    str sp, [r2]
    cps #0x1f
    mov sp, r1
    mov lr, #0
    cps #0x13

    /* User mode, with FIQ masked and Thumb state selected by the ELF entry bit. */
    mov r2, #0x50
    tst r0, #1
    orrne r2, r2, #0x20
    msr spsr_cxsf, r2
    bic lr, r0, #1
    mov r0, #0
    mov r1, #0
    mov r2, #0
    mov r3, #0
    mov r4, #0
    mov r5, #0
    mov r6, #0
    mov r7, #0
    mov r8, #0
    mov r9, #0
    mov r10, #0
    mov r11, #0
    mov r12, #0
    movs pc, lr

/* Save banked user SP/LR as well as PC and the complete interrupted CPSR. */
.macro save_frame
    sub sp, sp, #72
    stmia sp, {r0-r12}
    add r0, sp, #52
    stmia r0, {sp, lr}^
    nop
    str lr, [sp, #60]
    mrs r0, spsr
    str r0, [sp, #64]
.endm

.macro restore_frame
    ldr r0, [sp, #64]
    msr spsr_cxsf, r0
    ldr lr, [sp, #60]
    add r0, sp, #52
    ldmia r0, {sp, lr}^
    nop
    ldmia sp, {r0-r12}
    add sp, sp, #72
    movs pc, lr
.endm

.global MiniOSArmForegroundSvc
.type MiniOSArmForegroundSvc, %function
MiniOSArmForegroundSvc:
    save_frame
    and r0, r0, #31
    cmp r0, #0x10
    bne MiniOSArmKernelFault
    mov r0, sp
    mov r1, #0
    bl MiniOSForegroundGate
    restore_frame

.global MiniOSArmForegroundFault
.type MiniOSArmForegroundFault, %function
MiniOSArmForegroundFault:
    mov r2, #0
    b .Lforeground_fault

/* Only data aborts have a meaningful data fault address. */
.global MiniOSArmDataAbort
.type MiniOSArmDataAbort, %function
MiniOSArmDataAbort:
    mrc p15, 0, r2, c6, c0, 0
.Lforeground_fault:
    mrs r0, spsr
    and r0, r0, #31
    cmp r0, #0x10
    bne MiniOSArmKernelFault
    /* A failed child never resumes. Restore the next task from supervisor mode. */
    cpsid if
    cps #0x13
    sub sp, sp, #72
    str r2, [sp]
    mov r0, sp
    mov r1, #2
    bl MiniOSForegroundGate
    restore_frame

.global MiniOSArmForegroundIrq
.type MiniOSArmForegroundIrq, %function
MiniOSArmForegroundIrq:
    /* The platform IRQ shim saved r0 before inspecting SPSR. */
    pop {r0}
    sub lr, lr, #4
    save_frame
    bl MiniOSArmForegroundInterrupt
    cmp r0, #0
    beq .Lrestore
    mov r0, sp
    mov r1, #1
    bl MiniOSForegroundGate
.Lrestore:
    restore_frame

.global MiniOSLeaveForeground
.type MiniOSLeaveForeground, %function
MiniOSLeaveForeground:
    cpsid if
    cps #0x12
    ldr sp, =__irq_stack_top
    cps #0x13
    ldr sp, =MiniOSArmSavedForegroundStack
    ldr sp, [sp]
    b .Lresume_kernel

.Lresume_kernel:
    cpsid if
    cps #0x13
    pop {r4-r12, pc}

.section .bss.foreground, "aw", %nobits
.balign 4
.global MiniOSArmSavedForegroundStack
MiniOSArmSavedForegroundStack:
    .skip 4

#if __ARM_ARCH >= 7
.section .text, "ax"
/* PSCI CPU_ON, HVC conduit on virt. Both kernel instruction sets call this A32 stub. */
.global MiniOSArmCpuOn
.type MiniOSArmCpuOn, %function
MiniOSArmCpuOn:
    dsb sy
    hvc #0
    bx lr

.global MiniOSArmSecondary
.type MiniOSArmSecondary, %function
MiniOSArmSecondary:
    cpsid if, #0x13
    mov sp, r0
    adr r0, .Lworker_vectors
    mcr p15, 0, r0, c12, c0, 0
    isb
    mrc p15, 0, r0, c0, c0, 5
    and r0, r0, #255
    bl MiniOSArmWorker

.align 5
.Lworker_vectors:
    b .
    b .Lworker_fault
    b .Lworker_svc
    b .Lworker_fault
    b .Lworker_abort
    b .
    b .Lworker_irq
    b .

/* The SVC stack owns the C continuation even when IRQ or abort mode traps. */
.global MiniOSArmSlice
.type MiniOSArmSlice, %function
MiniOSArmSlice:
    push {r0, r4-r11, lr}
    ldr r1, [r0, #64]
    msr spsr_cxsf, r1
    ldr lr, [r0, #60]
    add r1, r0, #52
    ldmia r1, {sp, lr}^
    nop
    ldmia r0, {r0-r12}
    movs pc, lr

.Lworker_irq:
    sub lr, lr, #4
    srsdb sp!, #0x13
    cpsid if, #0x13
    push {r0-r12}
    mov r0, #1
    b .Lworker_save
.Lworker_fault:
    mov r2, #0
    b .Lworker_report
.Lworker_abort:
    mrc p15, 0, r2, c6, c0, 0
.Lworker_report:
    cpsid if, #0x13
    ldr r1, [sp]
    str r2, [r1]
    mov r0, #2
    pop {r1, r4-r11, pc}
.Lworker_svc:
    srsdb sp!, #0x13
    push {r0-r12}
    mov r0, #0
.Lworker_save:
    ldr r1, [sp, #60]
    mov r2, #0
1:
    ldr r3, [sp, r2]
    str r3, [r1, r2]
    add r2, r2, #4
    cmp r2, #52
    blo 1b
    add r2, r1, #52
    stmia r2, {sp, lr}^
    nop
    ldr r2, [sp, #52]
    ldr r3, [sp, #56]
    str r2, [r1, #60]
    str r3, [r1, #64]
    add sp, sp, #60
    pop {r1, r4-r11, pc}
#endif
