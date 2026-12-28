/**
 * @file function.h
 * @brief Selects the function emitter for the compiler target and calling convention.
 */

#ifndef XOS_ASM_ARCH_FUNCTION_H
#define XOS_ASM_ARCH_FUNCTION_H

#if !defined(XOS_ASM_STUB) && !defined(__arm64e__) && !defined(_M_ARM64EC) && \
    !defined(__AARCH64EB__) && !defined(__mips16) && !defined(__mips_micromips) && !defined(_AIX)
#if defined(__aarch64__) || defined(_M_ARM64)
#include "arm64/leaf.h"
#define XOS_ASM_LEAF 1
#define XOS_ASM_NATIVE_FUNCTION 1
#elif defined(__riscv) && __riscv_xlen == 64 && !defined(__riscv_big_endian)
#include "riscv64/function.h"
#define XOS_ASM_NATIVE_FUNCTION 1
#elif defined(__riscv) && __riscv_xlen == 32 && !defined(__riscv_big_endian) && \
    !defined(__riscv_32e)
#include "riscv32/function.h"
#define XOS_ASM_NATIVE_FUNCTION 1
#elif defined(__i386__) || defined(_M_IX86)
#include "x86/function.h"
#define XOS_ASM_NATIVE_FUNCTION 1
#elif (defined(__thumb2__) || defined(_M_ARM)) && !defined(__ARMEB__)
#include "thumb/function.h"
#define XOS_ASM_NATIVE_FUNCTION 1
#elif defined(__arm__) && __ARM_ARCH >= 7 && !defined(__thumb__) && !defined(__ARMEB__)
#include "arm/function.h"
#define XOS_ASM_NATIVE_FUNCTION 1
#elif defined(__x86_64__) || defined(_M_X64)
#include "x86-64/leaf.h"
#define XOS_ASM_LEAF 1
#define XOS_ASM_NATIVE_FUNCTION 1
#elif (defined(__mips64) || defined(__mips64__)) && defined(_MIPS_SIM) && _MIPS_SIM == 3
#include "mips64/function.h"
#define XOS_ASM_NATIVE_FUNCTION 1
#elif defined(__mips__) && (!defined(_MIPS_SIM) || _MIPS_SIM == 1)
#include "mips32/function.h"
#define XOS_ASM_NATIVE_FUNCTION 1
#elif defined(__loongarch__) && __loongarch_grlen == 64
#include "loongarch64/function.h"
#define XOS_ASM_NATIVE_FUNCTION 1
#elif defined(__powerpc64__) && defined(_CALL_ELF) && _CALL_ELF == 2
#include "powerpc64/function.h"
#define XOS_ASM_NATIVE_FUNCTION 1
#elif defined(__powerpc__) && !defined(__powerpc64__)
#include "powerpc32/function.h"
#define XOS_ASM_NATIVE_FUNCTION 1
#elif defined(__s390x__)
#include "s390x/function.h"
#define XOS_ASM_NATIVE_FUNCTION 1
#elif defined(__sparc__) && (defined(__arch64__) || __SIZEOF_POINTER__ == 8)
#include "sparc64/function.h"
#define XOS_ASM_NATIVE_FUNCTION 1
#elif defined(__sparc__)
#include "sparc32/function.h"
#define XOS_ASM_NATIVE_FUNCTION 1
#endif
#endif

#if defined(XOS_ASM_ARCH_AAPCS32_FUNCTION_H) || defined(XOS_ASM_ARCH_RISCV_FUNCTION_H) || \
    defined(XOS_ASM_ARCH_WORD_FUNCTION_H) ||                                              \
    (defined(XOS_ASM_ARCH_X86_FUNCTION_H) &&                                              \
     (defined(__SSE2__) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)))
#include "integer-leaf.h"
#define XOS_ASM_LEAF 1
#endif

#endif
