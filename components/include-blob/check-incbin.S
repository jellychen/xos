/*
 * Assemble a small, always available input with the target's own compiler.
 * Check the object format too, as a cross build may find the host assembler.
 */
#if !defined(__PTRDIFF_MAX__) || __CHAR_BIT__ != 8
#error "Unsupported byte or address size"
#elif defined(XOS_INCLUDE_BLOB_MACHO) && defined(__MACH__) && defined(__APPLE__)
.section __TEXT,__const
#elif defined(XOS_INCLUDE_BLOB_ELF) && defined(__ELF__)
.section .rodata.xos_blob_check,"a",%progbits
.type xos_blob_check,%object
#else
#error "Unexpected object format"
#endif

.p2align 6
xos_blob_check:
.incbin __FILE__
.if (.-xos_blob_check) == 0
.error "Empty .incbin result"
.endif

#if defined(XOS_INCLUDE_BLOB_MACHO)
.subsections_via_symbols
#else
.size xos_blob_check, .-xos_blob_check
.section .note.GNU-stack,"",%progbits
#endif
