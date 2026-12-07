/* ARM1136 installs exceptions at physical zero and idles through CP15. */
.macro install_vectors table
    ldr r0, =\table
    mov r1, #0
1:
    ldr r2, [r0, r1]
    str r2, [r1]
    add r1, r1, #4
    cmp r1, #64
    blo 1b
    mcr p15, 0, r1, c7, c10, 4
    mcr p15, 0, r1, c7, c5, 0
    mcr p15, 0, r1, c7, c5, 4
.endm

.macro prepare_wait
    mov r0, #0
.endm

.macro wait_for_irq
    mcr p15, 0, r0, c7, c0, 4
.endm

#include "arch/arm-common/boot.inc"
