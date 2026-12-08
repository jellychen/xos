/* Start in protected mode and install an identity map before entering long mode. */
.macro enter_kernel_mode
    /* One 1 GiB identity window, split into 512 two-megabyte pages. */
    mov $.Lpdpt + 3, %eax
    mov %eax, .Lpml4
    mov $.Lpage_directory + 3, %eax
    mov %eax, .Lpdpt
    mov $.Lpage_directory, %edi
    mov $0x83, %eax
    mov $512, %ecx
1:
    mov %eax, (%edi)
    add $8, %edi
    add $0x200000, %eax
    loop 1b

    mov %cr4, %eax
    or $(1 << 5), %eax
    mov %eax, %cr4
    mov $.Lpml4, %eax
    mov %eax, %cr3
    mov $0xc0000080, %ecx
    rdmsr
    or $(1 << 8), %eax
    wrmsr
    mov %cr0, %eax
    or $(1 << 31), %eax
    mov %eax, %cr0
    ljmp $0x18, $.Llong_mode

.code64
.Llong_mode:
    mov $__stack_top, %rsp
.endm

#include "arch/pc-common/boot.inc"

.section .bss.boot, "aw", @nobits
.balign 4096
.global MiniOSPcPageRoot
MiniOSPcPageRoot:
.Lpml4:
    .skip 4096
.global MiniOSPcPageDirectoryPointer
MiniOSPcPageDirectoryPointer:
.Lpdpt:
    .skip 4096
.global MiniOSPcPageDirectory
MiniOSPcPageDirectory:
.Lpage_directory:
    .skip 4096
