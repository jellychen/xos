/**
 * @file select.h
 * @brief Selects exactly one encoder using target compiler macros.
 */

#ifndef XOS_ASM_ARCH_SELECT_H
#define XOS_ASM_ARCH_SELECT_H

#if defined(__arm64e__) || defined(_M_ARM64EC) || defined(__mips16) ||              \
    defined(__mips_micromips) || defined(__ARMEB__) || defined(__ARM_BIG_ENDIAN) || \
    defined(__AARCH64EB__) || defined(__riscv_big_endian) ||                        \
    (defined(__powerpc64__) && (!defined(_CALL_ELF) || _CALL_ELF != 2))
#include "unsupported/encode.h"
#elif defined(__i386__) || defined(_M_IX86)
#include "x86/encode.h"
#elif defined(__x86_64__) || defined(_M_X64)
#include "x86-64/encode.h"
#elif defined(__s390x__)
#include "s390x/encode.h"
#elif defined(__aarch64__) || defined(_M_ARM64)
#include "arm64/encode.h"
#elif defined(__thumb__) || defined(_M_ARM)
#include "thumb/encode.h"
#elif defined(__arm__)
#include "arm/encode.h"
#elif defined(__riscv) && __riscv_xlen == 64
#include "riscv64/encode.h"
#elif defined(__riscv) && __riscv_xlen == 32
#include "riscv32/encode.h"
#elif defined(__mips64) || defined(__mips64__)
#include "mips64/encode.h"
#elif defined(__powerpc64__)
#include "powerpc64/encode.h"
#elif defined(__loongarch__) && __loongarch_grlen == 64
#include "loongarch64/encode.h"
#elif defined(__sparc__) && (defined(__arch64__) || __SIZEOF_POINTER__ == 8)
#include "sparc64/encode.h"
#elif defined(__mips__)
#include "mips32/encode.h"
#elif defined(__powerpc__)
#include "powerpc32/encode.h"
#elif defined(__sparc__)
#include "sparc32/encode.h"
#elif defined(__m68k__) && !defined(__mcoldfire__)
#include "m68k/encode.h"
#elif defined(__alpha__)
#include "alpha64/encode.h"
#else
#include "unsupported/encode.h"
#endif

#endif
