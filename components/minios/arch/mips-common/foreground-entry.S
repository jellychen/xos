/* MIPS32 user entry and syscall/interrupt frame. k0/k1 are reserved to the kernel. */
.set noreorder
.set noat
/* Keep both PC16 exception branches within range as the kernel grows. */
.section .text.vectors, "ax"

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
 .Lresume_kernel:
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
    mfc0 $k0, $15, 1
    andi $k0, $k0, 0x3ff
    sll $k0, $k0, 2
    lui $sp, %hi(.Lkernel_sp)
    addu $sp, $sp, $k0
    lw $sp, %lo(.Lkernel_sp)($sp)
    addiu $sp, $sp, -152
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
    sw $zero, 108($sp)  /* Padding inside the transferable integer frame. */
    sw $k0, 96($sp)
    sw $s0, 112($sp)
    sw $s1, 116($sp)
    sw $s2, 120($sp)
    sw $s3, 124($sp)
    sw $s4, 128($sp)
    sw $s5, 132($sp)
    sw $s6, 136($sp)
    sw $s7, 140($sp)
    sw $fp, 144($sp)
    sw $k1, 100($sp)

    mfc0 $t1, $15, 1
    andi $t1, $t1, 0x3ff
    bnez $t1, .Lworker_trap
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
    sw $t1, 148($sp)
    addiu $t2, $zero, -32
    and $t1, $t1, $t2
    mtc0 $t1, $12
    ehb
    addiu $a0, $sp, 16
    jal MiniOSForegroundGate
    move $a1, $zero
.Lreturn_user:
    lw $t1, 148($sp)
    mtc0 $t1, $12
    ehb
    b .Lrestore
    nop

.Lirq:
    mfc0 $t0, $14
    sw $t0, 104($sp)
    jal MiniOSMipsForegroundInterrupt
    nop
    beqz $v0, .Lrestore
    nop
    addiu $a0, $sp, 16
    jal MiniOSForegroundGate
    addiu $a1, $zero, 1
    b .Lrestore
    nop

/* A TLB load/store exception records BadVAddr. Other traps must not reuse it. */
.macro fault_address
    andi $t3, $t0, 0x78
    xori $t3, $t3, 8
    mfc0 $t4, $8
    movn $t4, $zero, $t3
.endm

.Lfault:
    fault_address
    sw $t4, 16($sp)
    /* The next runnable task may be sleeping on the console. Permit kernel IRQs. */
    mfc0 $t1, $12
    sw $t1, 148($sp)
    addiu $t2, $zero, -32
    and $t1, $t1, $t2
    mtc0 $t1, $12
    ehb
    addiu $a0, $sp, 16
    jal MiniOSForegroundGate
    addiu $a1, $zero, 2
    b .Lreturn_user
    nop

.Lrestore:
    lw $k0, 104($sp)
    mtc0 $k0, $14
    ehb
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
    lw $s0, 112($sp)
    lw $s1, 116($sp)
    lw $s2, 120($sp)
    lw $s3, 124($sp)
    lw $s4, 128($sp)
    lw $s5, 132($sp)
    lw $s6, 136($sp)
    lw $s7, 140($sp)
    lw $fp, 144($sp)
    lw $sp, 16($sp)
    eret

/* Borrow a complete frame from the controller, retaining the worker's
 * C continuation on its own kernel stack. The exception path reconstructs
 * this same frame address from the hardware CPU number. */
.global MiniOSMipsSlice
.type MiniOSMipsSlice, @function
MiniOSMipsSlice:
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
    sw $a0, 44($sp)
    sll $t0, $a1, 2
    lui $t1, %hi(.Lkernel_sp)
    addu $t1, $t1, $t0
    sw $sp, %lo(.Lkernel_sp)($t1)
    addiu $sp, $a0, -16
    ori $k0, $zero, 0x8013
    mtc0 $k0, $12
    ehb
    b .Lrestore
    nop

.Lworker_trap:
    mtc0 $zero, $12
    ehb
    mfc0 $t2, $14
    andi $t1, $t0, 0x7c
    beqz $t1, .Lworker_copy
    ori $v0, $zero, 1
    ori $v0, $zero, 2
    bltz $t0, .Lworker_fault
    ori $t3, $zero, 0x20
    bne $t1, $t3, .Lworker_fault
    nop
    addiu $t2, $t2, 4
    move $v0, $zero
.Lworker_copy:
    sw $t2, 104($sp)
    lw $t0, 196($sp)
    addiu $t1, $sp, 16
    addiu $t2, $sp, 148
1:
    lw $t3, 0($t1)
    addiu $t1, $t1, 4
    sw $t3, 0($t0)
    bne $t1, $t2, 1b
    addiu $t0, $t0, 4
.Lworker_done:
    b .Lresume_kernel
    addiu $sp, $sp, 152

.Lworker_fault:
    fault_address
    lw $t1, 196($sp)
    b .Lworker_done
    sw $t4, 0($t1)

.section .bss.foreground, "aw", @nobits
.balign 4
.Lkernel_sp:
    .skip 32
