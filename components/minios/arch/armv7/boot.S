/* Cortex-A15 installs its vector base through VBAR and supports WFI. */
.macro install_vectors table
    ldr r0, =\table
    mcr p15, 0, r0, c12, c0, 0
    isb
.endm

.macro prepare_wait
.endm

.macro wait_for_irq
    wfi
.endm

#include "arch/arm-common/boot.inc"
