/* Trusted Arm64 driver image. The loader enters at byte 64 of a page-aligned copy. */
ENTRY(MiniOSStartDriver)
SECTIONS
{
    . = 0;
    .module : {
        LONG(0x5652444d)
        LONG(1)
        LONG(0xb7)
        LONG(SIZEOF(.module))
        KEEP(*(.driver.name))
        . = 64;
        KEEP(*(.driver.entry))
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(4);
    }
    .unsupported : {
        *(.data* .bss* .sdata* .sbss* .got* .init_array* .fini_array* .tdata* .tbss*)
    }
    /DISCARD/ : { *(.eh_frame* .comment .note*) }
    ASSERT(MiniOSDriverName == 16, "Driver name missing")
    ASSERT(MiniOSStartDriver == 64, "Driver entry missing")
    ASSERT(SIZEOF(.module) <= 4096, "Driver exceeds one page")
    ASSERT(SIZEOF(.unsupported) == 0, "Keep mutable driver state in the instance")
}
