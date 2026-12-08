/* Malta MIPS32 Release 2 startup and exception entry, using kseg0 for RAM. */
.set noreorder
.set noat
.section .text.boot, "ax"
.Lvector_table:
    b MiniOSMipsForegroundException
    nop

/* All CPU exceptions in this build use this 4 KiB EBase page. */
.org 0x100
    b .Lfault
    nop
.org 0x180
    b .Lexception
    nop
.org 0x200
    b .Lfault
    nop

.global _start
.type _start, @function
_start:
    di
    ehb
    lui $sp, %hi(__stack_top)
    addiu $sp, $sp, %lo(__stack_top)
    lui $t0, %hi(__bss_start)
    addiu $t0, $t0, %lo(__bss_start)
    lui $t1, %hi(__bss_end)
    addiu $t1, $t1, %lo(__bss_end)
1:
    beq $t0, $t1, 2f
    nop
    sw $zero, 0($t0)
    b 1b
    addiu $t0, $t0, 4
2:
    lui $t0, %hi(.Lvector_table)
    addiu $t0, $t0, %lo(.Lvector_table)
    mtc0 $t0, $15, 1
    mtc0 $zero, $13
    /* Unmask CBUS UART IP4 while leaving global IE off. */
    ori $t0, $zero, 0x1000
    mtc0 $t0, $12
    ehb
    addiu $sp, $sp, -16
    jal MiniOSMain
    nop

.global MiniOSWaitForInterrupt
.type MiniOSWaitForInterrupt, @function
MiniOSWaitForInterrupt:
    ei
.Linterruptible:
    ehb
    wait
.Lawake:
    di
    ehb
    jr $ra
    nop

.Lexception:
    mfc0 $k0, $12
    andi $k0, $k0, 0x18
    bnez $k0, MiniOSMipsForegroundException
    nop
    /* A nonzero ExcCode is a synchronous exception. */
    mfc0 $t0, $13
    andi $t0, $t0, 0x7c
    bnez $t0, .Lfault
    nop
    mfc0 $t0, $14
    lui $t1, %hi(.Linterruptible)
    addiu $t1, $t1, %lo(.Linterruptible)
    subu $t0, $t0, $t1
    sltiu $t0, $t0, 8
    beqz $t0, 3f
    nop
    addiu $t0, $t1, 8
    mtc0 $t0, $14
3:
    addiu $sp, $sp, -24
    sw $ra, 16($sp)
    jal MiniOSPlatformInterrupt
    nop
    lw $ra, 16($sp)
    addiu $sp, $sp, 24
    eret

.global MiniOSMipsKernelFault
.Lfault:
MiniOSMipsKernelFault:
    di
    ehb
    lui $sp, %hi(__stack_top)
    addiu $sp, $sp, %lo(__stack_top)
    addiu $sp, $sp, -16
    jal MiniOSFault
    nop
