/* AArch64 entry for the boot CPU starting at EL1 or EL2. */
.section .text.boot, "ax"
.global _start
.type _start, %function
_start:
    msr daifset, #15
    mov x19, x0
    mov x20, x1
    mov x21, x2
    mrs x0, CurrentEL
    cmp x0, #8
    b.ne 1f

    /* EL1 runs AArch64 with the same exception masks and its own stack. */
    mov x0, #(1 << 31)
    msr hcr_el2, x0
    /* Let EL1 drive its physical timer and use an unshifted virtual counter. */
    mov x0, #3
    msr cnthctl_el2, x0
    msr cntvoff_el2, xzr
    mrs x0, cptr_el2
    bic x0, x0, #(1 << 10)
    msr cptr_el2, x0
    adr x0, 1f
    msr elr_el2, x0
    mov x0, #0x3c5
    msr spsr_el2, x0
    eret

1:
    msr spsel, #1
    /* Permit the kernel to switch the FP/SIMD bank and permit EL0 to use it. */
    mrs x0, cpacr_el1
    orr x0, x0, #(3 << 20)
    msr cpacr_el1, x0
    msr tpidrro_el0, xzr
    mrs x0, cntkctl_el1
    orr x0, x0, #2
    msr cntkctl_el1, x0
    isb
    ldr x0, =__stack_top
    mov sp, x0
    ldr x0, =__bss_start
    ldr x1, =__bss_end
2:
    cmp x0, x1
    b.hs 3f
    str xzr, [x0], #8
    b 2b
3:
    adr x0, .Lvector_table
    msr vbar_el1, x0
    isb
    mov x0, x19
    mov x1, x20
    mov x2, x21
    bl MiniOSArm64BootInfo
    bl MiniOSMain
    b .Lfault

/* PSCI provides the physical boot record in x0. */
.global MiniOSSecondaryEntry
.type MiniOSSecondaryEntry, %function
MiniOSSecondaryEntry:
    msr daifset, #15
    msr spsel, #1
    ldr x1, [x0]
    mov sp, x1
    ldr w1, [x0, #8]
    msr tpidrro_el0, x1
    mrs x0, cpacr_el1
    orr x0, x0, #(3 << 20)
    msr cpacr_el1, x0
    mrs x0, cntkctl_el1
    orr x0, x0, #2
    msr cntkctl_el1, x0
    adr x0, .Lvector_table
    msr vbar_el1, x0
    isb
    bl MiniOSSecondaryMain
    b .Lfault

.global MiniOSWaitForInterrupt
.type MiniOSWaitForInterrupt, %function
MiniOSWaitForInterrupt:
    msr daifclr, #2
.Lsleep:
    wfi
    msr daifset, #2
    ret

.macro vector handler
    b \handler
    .balign 128
.endm

.balign 2048
.Lvector_table:
    .rept 4
    vector .Lfault
    .endr
    vector .Lfault
    vector .Lirq
    .rept 2
    vector .Lfault
    .endr
    vector MiniOSUserSyncVector
    vector MiniOSUserIrqVector
    .rept 6
    vector .Lfault
    .endr

.Lirq:
    /* Skip WFI if an interrupt arrived just before it. */
    mrs x0, elr_el1
    adr x1, .Lsleep
    cmp x0, x1
    b.ne 4f
    add x0, x0, #4
    msr elr_el1, x0
4:
    str x30, [sp, #-16]!
    bl MiniOSPlatformInterrupt
    ldr x30, [sp], #16
    eret

.Lfault:
    msr daifset, #15
    bl MiniOSFault
