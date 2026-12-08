/* Armv6 and Armv7-A boot and exception entry in A32 state. */
.syntax unified
.arm
.section .text.boot, "ax"
.global _start
.type _start, %function
_start:
    cpsid if
    cps #0x12
    ldr sp, =__irq_stack_top
    cps #0x13
    ldr sp, =__stack_top

    ldr r0, =__bss_start
    ldr r1, =__bss_end
    mov r2, #0
1:
    cmp r0, r1
    strlo r2, [r0], #4
    blo 1b

    install_vectors .Lvector_table
    bl MiniOSMain
    b .Lfault

.global MiniOSWaitForInterrupt
.type MiniOSWaitForInterrupt, %function
MiniOSWaitForInterrupt:
    prepare_wait
    cpsie i
.Lsleep:
    wait_for_irq
    cpsid i
    bx lr

.align 5
.Lvector_table:
    .rept 8
    ldr pc, [pc, #24]
    .endr
    .word .Lfault, MiniOSArmForegroundFault, MiniOSArmForegroundSvc, MiniOSArmForegroundFault
    .word MiniOSArmForegroundFault, .Lfault, .Lirq, .Lfault

.Lirq:
    push {r0}
    mrs r0, spsr
    and r0, r0, #31
    cmp r0, #0x10
    beq MiniOSArmForegroundIrq
    pop {r0}
    /* Skip the wait instruction when IRQ was taken immediately after unmasking. */
    ldr r0, =.Lsleep + 4
    cmp lr, r0
    addeq lr, lr, #4
    push {r0, lr}
    bl MiniOSPlatformInterrupt
    pop {r0, lr}
    subs pc, lr, #4

.global MiniOSArmKernelFault
.Lfault:
MiniOSArmKernelFault:
    cpsid if
    cps #0x13
    ldr sp, =__stack_top
    bl MiniOSFault
