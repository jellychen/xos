/*
 * The first 256 bytes of each private trap area are the user frame.
 * The upper 128 bytes hold the suspended kernel caller and the optional
 * worker handoff pointer. No kernel address is imported from a user stack.
 */
.section .text.vectors, "ax"
.balign 4
.macro enter_kernel_frame
    addi sp, sp, -384
    sd ra, 256(sp)
    sd gp, 264(sp)
    sd tp, 272(sp)
    sd s0, 280(sp)
    sd s1, 288(sp)
    sd s2, 296(sp)
    sd s3, 304(sp)
    sd s4, 312(sp)
    sd s5, 320(sp)
    sd s6, 328(sp)
    sd s7, 336(sp)
    sd s8, 344(sp)
    sd s9, 352(sp)
    sd s10, 360(sp)
    sd s11, 368(sp)
.endm

.macro copy_user_frame dest, src
    li t0, 32
.Lcopy\@:
    ld t1, 0(\src)
    sd t1, 0(\dest)
    addi \src, \src, 8
    addi \dest, \dest, 8
    addi t0, t0, -1
    bnez t0, .Lcopy\@
.endm

.global MiniOSEnterForeground
.type MiniOSEnterForeground, @function
MiniOSEnterForeground:
    enter_kernel_frame
    sd zero, 376(sp)
    mv t0, sp
    addi t1, sp, 256
.Lzero:
    sd zero, 0(t0)
    addi t0, t0, 8
    bne t0, t1, .Lzero
    sd a0, 0(sp)
    sd a1, 16(sp)
    j .Lresume

.global MiniOSRiscvSlice
.type MiniOSRiscvSlice, @function
MiniOSRiscvSlice:
    enter_kernel_frame
    sd a0, 376(sp)
    mv a1, sp
    copy_user_frame a1, a0

.Lresume:
    csrw mscratch, sp
    la t0, .Ltrap
    csrw mtvec, t0
    ld t0, 0(sp)
    csrw mepc, t0
    /* Clear MPP, MPRV and floating-point/vector access before user return. */
    csrw mstatus, zero
    ld ra, 8(sp)
    ld gp, 24(sp)
    csrr tp, mhartid
    ld t0, 40(sp)
    ld t1, 48(sp)
    ld t2, 56(sp)
    ld s0, 64(sp)
    ld s1, 72(sp)
    ld a0, 80(sp)
    ld a1, 88(sp)
    ld a2, 96(sp)
    ld a3, 104(sp)
    ld a4, 112(sp)
    ld a5, 120(sp)
    ld a6, 128(sp)
    ld a7, 136(sp)
    ld s2, 144(sp)
    ld s3, 152(sp)
    ld s4, 160(sp)
    ld s5, 168(sp)
    ld s6, 176(sp)
    ld s7, 184(sp)
    ld s8, 192(sp)
    ld s9, 200(sp)
    ld s10, 208(sp)
    ld s11, 216(sp)
    ld t3, 224(sp)
    ld t4, 232(sp)
    ld t5, 240(sp)
    ld t6, 248(sp)
    ld sp, 16(sp)
    mret

.balign 4
.Ltrap:
    csrrw sp, mscratch, sp
    sd t0, 40(sp)
    csrr t0, mscratch
    sd t0, 16(sp)
    csrw mscratch, sp
    la t0, .Lfault
    csrw mtvec, t0
    sd ra, 8(sp)
    sd gp, 24(sp)
    sd tp, 32(sp)
    sd t1, 48(sp)
    sd t2, 56(sp)
    sd s0, 64(sp)
    sd s1, 72(sp)
    sd a0, 80(sp)
    sd a1, 88(sp)
    sd a2, 96(sp)
    sd a3, 104(sp)
    sd a4, 112(sp)
    sd a5, 120(sp)
    sd a6, 128(sp)
    sd a7, 136(sp)
    sd s2, 144(sp)
    sd s3, 152(sp)
    sd s4, 160(sp)
    sd s5, 168(sp)
    sd s6, 176(sp)
    sd s7, 184(sp)
    sd s8, 192(sp)
    sd s9, 200(sp)
    sd s10, 208(sp)
    sd s11, 216(sp)
    sd t3, 224(sp)
    sd t4, 232(sp)
    sd t5, 240(sp)
    sd t6, 248(sp)
    ld gp, 264(sp)
    ld tp, 272(sp)
    /* End any interrupted user reservation before switching threads. */
    sc.d zero, zero, (sp)
    csrr t0, mepc
    sd t0, 0(sp)
    csrr t1, mcause
    bltz t1, .Linterrupt
    li t2, 8
    bne t1, t2, .Luser_fault
    /* ECALL has a fixed four-byte encoding even with compressed code. */
    addi t0, t0, 4
    sd t0, 0(sp)
    li a1, 0
    j .Ldispatch
.Linterrupt:
    andi t1, t1, 0x7ff
    li t2, 11
    beq t1, t2, .Lexternal
    li t2, 7
    bne t1, t2, .Lfault
    li t0, 128
    csrc mie, t0
    li a1, 1
    j .Ldispatch
.Lexternal:
    call MiniOSRiscvExternal
    j .Lresume
.Luser_fault:
    li t2, 2
    bne t1, t2, .Laddress
    li a1, 3
    j .Ldispatch
.Laddress:
    csrr t0, mtval
    sd t0, 0(sp)
    li a1, 2
.Ldispatch:
    ld t0, 376(sp)
    bnez t0, .Lcollect
    mv a0, sp
    call MiniOSForegroundGate
    j .Lresume
.Lcollect:
    mv a0, a1
    mv a2, t0
    mv a3, sp
    copy_user_frame a2, a3

.global MiniOSLeaveForeground
.type MiniOSLeaveForeground, @function
MiniOSLeaveForeground:
    csrr sp, mscratch
    ld ra, 256(sp)
    ld gp, 264(sp)
    ld tp, 272(sp)
    ld s0, 280(sp)
    ld s1, 288(sp)
    ld s2, 296(sp)
    ld s3, 304(sp)
    ld s4, 312(sp)
    ld s5, 320(sp)
    ld s6, 328(sp)
    ld s7, 336(sp)
    ld s8, 344(sp)
    ld s9, 352(sp)
    ld s10, 360(sp)
    ld s11, 368(sp)
    addi sp, sp, 384
    ret
.balign 4
.Lfault:
    tail MiniOSFault
