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

.global MiniOSArmForegroundSvc
.type MiniOSArmForegroundSvc, %function
MiniOSArmForegroundSvc:
    /* Supervisor SP still points at the saved kernel function frame. */
    push {r0-r3, r12, lr}
    mrs r0, spsr
    and r0, r0, #31
    cmp r0, #0x10
    bne MiniOSArmKernelFault
    ldr r1, [sp]
    ldr r2, [sp, #4]
    ldr r3, [sp, #8]
    ldr r0, [sp, #16]
    bl MiniOSForegroundSyscall
    str r0, [sp]
    pop {r0-r3, r12, lr}
    movs pc, lr

.global MiniOSArmForegroundFault
.type MiniOSArmForegroundFault, %function
MiniOSArmForegroundFault:
    mrs r0, spsr
    and r0, r0, #31
    cmp r0, #0x10
    bne MiniOSArmKernelFault
    mov r0, #139
    b .Lresume_kernel

.global MiniOSArmForegroundIrq
.type MiniOSArmForegroundIrq, %function
MiniOSArmForegroundIrq:
    /* The platform IRQ shim saved r0 before inspecting SPSR. */
    pop {r0}
    push {r0-r3, r12, lr}
    bl MiniOSArmForegroundInterrupt
    cmp r0, #0
    bne .Lexpired
    pop {r0-r3, r12, lr}
    subs pc, lr, #4
.Lexpired:
    add sp, sp, #24
    mov r0, #124
    b .Lresume_kernel

.global MiniOSLeaveForeground
.type MiniOSLeaveForeground, %function
MiniOSLeaveForeground:
    /* The syscall shim saved six words, and the C call may have allocated stack space. */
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
