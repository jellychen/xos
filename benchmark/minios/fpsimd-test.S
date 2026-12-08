/* Keep all vector registers live across a timer preemption and explicit scheduler yield. */
.section .text.fpsimd_check, "ax"

.macro seed index
    add x5, x0, #\index
    dup v\index\().2d, x5
.endm

.macro verify index
    add x5, x0, #\index
    umov x6, v\index\().d[0]
    umov x7, v\index\().d[1]
    cmp x6, x5
    b.ne .Lfail
    cmp x7, x5
    b.ne .Lfail
.endm

.global ExerciseFpsimd
.type ExerciseFpsimd, %function
ExerciseFpsimd:
    sub sp, sp, #144
    stp q8, q9, [sp, #0]
    stp q10, q11, [sp, #32]
    stp q12, q13, [sp, #64]
    stp q14, q15, [sp, #96]
    mrs x5, fpcr
    mrs x6, fpsr
    stp x5, x6, [sp, #128]

    msr fpcr, x1
    msr fpsr, x2
    .irp index,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    seed \index
    .endr

.Lincrement:
    ldaxr w5, [x3]
    add w5, w5, #1
    stlxr w6, w5, [x3]
    cbnz w6, .Lincrement
.Lrendezvous:
    /* The other thread cannot arrive until the scheduler timer preempts the first. */
    ldar w5, [x3]
    cmp w5, #2
    b.lo .Lrendezvous

    mov x4, x0
    mov x8, #2
    svc #0
    mov x0, x4
    .irp index,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31
    verify \index
    .endr
    mrs x5, fpcr
    mrs x6, fpsr
    cmp x5, x1
    b.ne .Lfail
    cmp x6, x2
    b.ne .Lfail
    mov w0, #1
    b .Lrestore

.Lfail:
    mov w0, #0
.Lrestore:
    ldp x5, x6, [sp, #128]
    msr fpcr, x5
    msr fpsr, x6
    ldp q8, q9, [sp, #0]
    ldp q10, q11, [sp, #32]
    ldp q12, q13, [sp, #64]
    ldp q14, q15, [sp, #96]
    add sp, sp, #144
    ret
