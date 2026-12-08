/* Place the validated system volume inside the kernel's read-only image. */
.section .rodata.system, "a"
.balign 16
.global MiniOSEmbeddedRom
.global MiniOSEmbeddedRomEnd
MiniOSEmbeddedRom:
    .incbin MINIOS_EMBEDDED_IMAGE
MiniOSEmbeddedRomEnd:
