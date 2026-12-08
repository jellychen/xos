/* Foreground programs place executable and data pages on separate sides of the code limit. */
ENTRY(_start)

PHDRS
{
    text PT_LOAD FLAGS(5);
    data PT_LOAD FLAGS(6);
}

SECTIONS
{
    . = 0x00400000;
    .text : { *(.text .text.*) *(.rodata .rodata.*) } :text
    ASSERT(. <= 0x00408000, "Foreground user text exceeds its region")

    . = 0x00408000;
    .data : { *(.data .data.* .sdata .sdata.* .got) } :data
    .bss (NOLOAD) : { *(.bss .bss.* COMMON) } :data
    ASSERT(. <= 0x0041d000, "Foreground user data overlaps the stack guard")

    /DISCARD/ : { *(.eh_frame .note.GNU-stack .ARM.exidx* .ARM.extab* .MIPS.abiflags .reginfo .pdr) }
}
