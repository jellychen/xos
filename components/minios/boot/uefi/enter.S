/* Final UEFI handoff after ExitBootServices and a cache clean of the payloads. */
#include "arch/arm64/boot-info.h"

.text
.global MiniOSEfiEnter
MiniOSEfiEnter:
    /* x0 = kernel entry, x1 = DTB, x2 = DTB size. Keep x2 for the kernel. */
    mov x9, x0
    mov x0, x1
    ldr x1, =MINIOS_UEFI_BOOT_TAG
    msr daifset, #15
    dsb sy
    ic iallu
    dsb sy
    isb

    mov x11, #0x1005       /* SCTLR.I | SCTLR.C | SCTLR.M */
    mrs x10, CurrentEL
    cmp x10, #8
    b.eq 1f
    mrs x10, sctlr_el1
    bic x10, x10, x11
    msr sctlr_el1, x10
    b 2f
1:
    mrs x10, sctlr_el2
    bic x10, x10, x11
    msr sctlr_el2, x10
2:
    isb
    br x9
