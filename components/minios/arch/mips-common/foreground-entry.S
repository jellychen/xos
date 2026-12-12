/* MIPS32 user entry and syscall/interrupt frame. k0/k1 are reserved to the kernel. */
.set noreorder
.set noat
.section .text, "ax"

.global MiniOSEnterForeground
.type MiniOSEnterForeground, @function
MiniOSEnterForeground:
    addiu $sp, $sp, -48
    sw $s0, 0($sp)
    sw $s1, 4($sp)
    sw $s2, 8($sp)
    sw $s3, 12($sp)
    sw $s4, 16($sp)
    sw $s5, 20($sp)
    sw $s6, 24($sp)
    sw $s7, 28($sp)
    sw $gp, 32($sp)
    sw $fp, 36($sp)
    sw $ra, 40($sp)
    lui $k0, %hi(.Lkernel_sp)
    sw $sp, %lo(.Lkernel_sp)($k0)

    mtc0 $a0, $14
    /* Leave the O32 caller's mandatory outgoing argument area. */
    addiu $sp, $a1, -16
    mfc0 $k0, $12
    addiu $k1, $zero, -32
    and $k0, $k0, $k1
    ori $k0, $k0, 0x13
    mtc0 $k0, $12
    ehb
    mthi $zero
    mtlo $zero
    move $1, $zero
    move $v0, $zero
    move $v1, $zero
    move $a0, $zero
    move $a1, $zero
    move $a2, $zero
    move $a3, $zero
    move $t0, $zero
    move $t1, $zero
    move $t2, $zero
    move $t3, $zero
    move $t4, $zero
    move $t5, $zero
    move $t6, $zero
    move $t7, $zero
    move $t8, $zero
    move $t9, $zero
    move $s0, $zero
    move $s1, $zero
    move $s2, $zero
    move $s3, $zero
    move $s4, $zero
    move $s5, $zero
    move $s6, $zero
    move $s7, $zero
    move $gp, $zero
    move $fp, $zero
    move $ra, $zero
    move $k0, $zero
    move $k1, $zero
    eret

.global MiniOSLeaveForeground
.type MiniOSLeaveForeground, @function
MiniOSLeaveForeground:
    move $v0, $a0
.Lleave:
    mfc0 $k0, $12
    addiu $k1, $zero, -32
    and $k0, $k0, $k1
    mtc0 $k0, $12
    ehb
    lui $k0, %hi(.Lkernel_sp)
    lw $sp, %lo(.Lkernel_sp)($k0)
    lw $s0, 0($sp)
    lw $s1, 4($sp)
    lw $s2, 8($sp)
    lw $s3, 12($sp)
    lw $s4, 16($sp)
    lw $s5, 20($sp)
    lw $s6, 24($sp)
    lw $s7, 28($sp)
    lw $gp, 32($sp)
    lw $fp, 36($sp)
    lw $ra, 40($sp)
    jr $ra
    addiu $sp, $sp, 48

.global MiniOSMipsForegroundException
.type MiniOSMipsForegroundException, @function
MiniOSMipsForegroundException:
    mfc0 $k0, $12
    andi $k0, $k0, 0x18
    addiu $k1, $zero, 0x10
    bne $k0, $k1, MiniOSMipsKernelFault
    nop

    move $k1, $sp
    lui $k0, %hi(.Lkernel_sp)
    lw $sp, %lo(.Lkernel_sp)($k0)
    addiu $sp, $sp, -120
    /* The first 16 bytes are the O32 caller's outgoing argument area. */
    sw $k1, 16($sp)
    sw $1, 20($sp)
    sw $v0, 24($sp)
    sw $v1, 28($sp)
    sw $a0, 32($sp)
    sw $a1, 36($sp)
    sw $a2, 40($sp)
    sw $a3, 44($sp)
    sw $t0, 48($sp)
    sw $t1, 52($sp)
    sw $t2, 56($sp)
    sw $t3, 60($sp)
    sw $t4, 64($sp)
    sw $t5, 68($sp)
    sw $t6, 72($sp)
    sw $t7, 76($sp)
    sw $t8, 80($sp)
    sw $t9, 84($sp)
    sw $gp, 88($sp)
    sw $ra, 92($sp)
    mfhi $k0
    mflo $k1
    sw $k0, 96($sp)
    sw $k1, 100($sp)

    mfc0 $t0, $13
    andi $t1, $t0, 0x7c
    beqz $t1, .Lirq
    addiu $t2, $zero, 0x20
    bne $t1, $t2, .Lfault
    nop
    /* The native syscall ABI places syscall outside branch delay slots. */
    bltz $t0, .Lfault
    nop
    mfc0 $t0, $14
    addiu $t0, $t0, 4
    /* Nested timer and UART IRQs must use the kernel wait shim. Preserve
       the user EPC and return mode before allowing a syscall to sleep. */
    sw $t0, 104($sp)
    mfc0 $t1, $12
    sw $t1, 108($sp)
    addiu $t2, $zero, -32
    and $t1, $t1, $t2
    mtc0 $t1, $12
    ehb
    move $a3, $a2
    move $a2, $a1
    move $a1, $a0
    jal MiniOSForegroundSyscall
    move $a0, $v0
    lw $t0, 104($sp)
    lw $t1, 108($sp)
    mtc0 $t0, $14
    mtc0 $t1, $12
    ehb
    b .Lrestore
    sw $v0, 24($sp)

.Lirq:
    jal MiniOSMipsForegroundInterrupt
    nop
    beqz $v0, .Lrestore
    nop
    b .Lleave
    addiu $v0, $zero, 124

.Lfault:
    b .Lleave
    addiu $v0, $zero, 139

.Lrestore:
    lw $k0, 96($sp)
    lw $k1, 100($sp)
    mthi $k0
    mtlo $k1
    lw $1, 20($sp)
    lw $v0, 24($sp)
    lw $v1, 28($sp)
    lw $a0, 32($sp)
    lw $a1, 36($sp)
    lw $a2, 40($sp)
    lw $a3, 44($sp)
    lw $t0, 48($sp)
    lw $t1, 52($sp)
    lw $t2, 56($sp)
    lw $t3, 60($sp)
    lw $t4, 64($sp)
    lw $t5, 68($sp)
    lw $t6, 72($sp)
    lw $t7, 76($sp)
    lw $t8, 80($sp)
    lw $t9, 84($sp)
    lw $gp, 88($sp)
    lw $ra, 92($sp)
    lw $sp, 16($sp)
    eret

.section .bss.foreground, "aw", @nobits
.balign 4
.Lkernel_sp:
    .skip 4
