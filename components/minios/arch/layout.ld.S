/* Every target links its boot shim and freestanding kernel using this layout. */
ENTRY(_start)

PHDRS
{
    text PT_LOAD FLAGS(5);
    rodata PT_LOAD FLAGS(4);
    data PT_LOAD FLAGS(6);
}

SECTIONS
{
    . = MINIOS_LINK_BASE;
    __image_start = .;

    .text : {
#ifdef MINIOS_MULTIBOOT
        KEEP(*(.multiboot))
#endif
        KEEP(*(.text.boot))
        KEEP(*(.text.vectors))
        *(.text .text.*)
    } :text

    .rodata ALIGN(4096) : {
        __rodata_start = .;
        *(.rodata .rodata.*)
        . = ALIGN(8);
        __platform_drivers = .;
        KEEP(*(.minios.drivers))
        __platform_drivers_end = .;
    } :rodata

    .data ALIGN(4096) : {
        __data_start = .;
        *(.data .data.* .sdata .sdata.* .got)
        /* Keep the Multiboot flat image's file extent explicit even with no initialized data. */
        BYTE(0)
        __load_end = .;
    } :data

    .init_array : {
        KEEP(*(.init_array .init_array.* .ctors .ctors.*))
    } :data

#if defined(__arm__) && defined(MINIOS_FOREGROUND_USER)
    .bss ALIGN(16384) (NOLOAD) : {
#else
    .bss ALIGN(4096) (NOLOAD) : {
#endif
        __bss_start = .;
        *(.bss .bss.* .sbss .sbss.* COMMON)
        . = ALIGN(16);
        __bss_end = .;
    } :data

    .stack (NOLOAD) : {
        . += 16384;
        __stack_top = .;
#ifdef __arm__
        . += 4096;
        __irq_stack_top = .;
#endif
        __image_end = .;
    } :data

    /DISCARD/ : {
        *(.eh_frame .note.GNU-stack .ARM.exidx* .ARM.extab* .MIPS.abiflags .reginfo .pdr)
    }

#ifdef __aarch64__
    ASSERT(_start == __image_start, "Arm64 flat image must begin at _start")
    ASSERT(__image_end <= __image_start + 0x200000, "Arm64 kernel mapping exceeds 2 MiB")
    ASSERT(__image_end <= MINIOS_SYSTEM_BASE, "Arm64 kernel overlaps the system image")
#endif
#ifdef MINIOS_MULTIBOOT
    ASSERT(__image_end <= 0x00200000, "PC kernel and embedded system must fit in the supervisor window")
#endif
#if defined(__arm__) && defined(MINIOS_FOREGROUND_USER)
    ASSERT(__image_end <= ((MINIOS_LINK_BASE & ~0xfffff) + 0x100000),
           "ARM32 kernel and embedded system must fit in the supervisor section")
#endif
    ASSERT(SIZEOF(.init_array) == 0, "Kernel cannot run global constructors")
}
