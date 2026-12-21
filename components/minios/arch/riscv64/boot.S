/*
 * QEMU virt with no resident firmware. All harts leave the boot ROM at
 * the same address. Hold secondaries outside the BSS during initialization.
 */
.section .text.boot, "ax"
.balign 4
.global _start
.type _start, @function
_start:
    csrw mie, zero
    csrw mstatus, zero
    csrw satp, zero
    csrw medeleg, zero
    csrw mideleg, zero
    csrr a0, mhartid
    li t0, 8
    bgeu a0, t0, .Lpark
    la t0, .Lbooting
    bnez a0, .Lsecondary
    la sp, __stack_top
    la t1, __bss_start
    la t2, __bss_end
.Lclear:
    bgeu t1, t2, .Lpublish
    sd zero, 0(t1)
    addi t1, t1, 8
    j .Lclear
.Lpublish:
    fence rw, w
    sw zero, 0(t0)
    j .Lstart
.Lsecondary:
    lw t1, 0(t0)
    bnez t1, .Lsecondary
    fence r, rw
    la sp, MiniOSRiscvStacks
    slli t1, a0, 12
    add sp, sp, t1
.Lstart:
    la t0, .Lfault
    csrw mtvec, t0
    /* Sv39 limits user access. Machine mode uses physical addresses. */
    li t0, -1
    csrw pmpaddr0, t0
    li t0, 15
    csrw pmpcfg0, t0
    bnez a0, .Lworker
    /* a1 still points to the boot ROM's flattened device tree. */
    mv a0, a1
    call MiniOSRiscvDiscover
    tail MiniOSMain
.Lworker:
    tail MiniOSRiscvWorker
.balign 4
.Lfault:
    tail MiniOSFault
.Lpark:
    wfi
    j .Lpark
.size _start, . - _start

.section .data, "aw"
.balign 4
.Lbooting:
    .word 1
