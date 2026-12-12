/* AArch64 user ELF with final permissions represented by its loadable segments. */
ENTRY(_start)
PHDRS {
    text PT_LOAD FLAGS(5);
    rodata PT_LOAD FLAGS(4);
    data PT_LOAD FLAGS(6);
}
SECTIONS {
    . = 0x100000000;
    .text : { *(.text .text.*) } :text
    .rodata ALIGN(4096) : { *(.rodata .rodata.*) } :rodata
    .data ALIGN(4096) : { *(.data .data.*) *(.got .got.*) BYTE(0) } :data
    .bss : {
        __minios_bss_start = .;
        *(.bss .bss.* COMMON)
        __minios_bss_end = .;
    } :data
    /DISCARD/ : { *(.eh_frame .note.GNU-stack) }
}
