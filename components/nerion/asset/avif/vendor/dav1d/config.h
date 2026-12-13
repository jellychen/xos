/**
 * @file config.h
 * @brief Configure the pinned dav1d release for portable C-only texture decoding.
 */

#ifndef NXR_ASSET_AVIF_DAV1D_CONFIG_H
#define NXR_ASSET_AVIF_DAV1D_CONFIG_H

#include "../nxr-avif-symbols.h"

#define CONFIG_8BPC 1
#define CONFIG_16BPC 1
#define CONFIG_LOG 1
#define HAVE_ASM 0
#define TRIM_DSP_FUNCTIONS 1

// The C decoder supports both byte orders and does not need CPU extension detection.
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define ENDIANNESS_BIG 1
#else
#define ENDIANNESS_BIG 0
#endif

// The platform allocators, thread APIs and C language features are also used by the C path.
#if defined(_WIN32)
#define HAVE_IO_H 1
#define HAVE_POSIX_MEMALIGN 0
#define HAVE_UNISTD_H 0
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#else
#define HAVE_IO_H 0
#define HAVE_POSIX_MEMALIGN 1
#define HAVE_UNISTD_H 1
#endif
#define HAVE_SYS_TYPES_H 1
#define HAVE_PTHREAD_GETAFFINITY_NP 0
#define HAVE_PTHREAD_SETAFFINITY_NP 0
#define HAVE_PTHREAD_NP_H 0
#define HAVE_PTHREAD_SETNAME_NP 0
#define HAVE_PTHREAD_SET_NAME_NP 0
#define HAVE_DLSYM 0
#define HAVE_GETAUXVAL 0
#define HAVE_ELF_AUX_INFO 0
#define HAVE_MEMALIGN 0
#define HAVE_ALIGNED_ALLOC 0
#if !defined(_MSC_VER) || defined(__clang__) || _MSC_VER >= 1928
#define HAVE_C11_GENERIC 1
#else
#define HAVE_C11_GENERIC 0
#endif

#if defined(__aarch64__) || defined(_M_ARM64) || defined(_M_ARM64EC)
#define ARCH_AARCH64 1
#else
#define ARCH_AARCH64 0
#endif
#if defined(__arm__) || defined(_M_ARM)
#define ARCH_ARM 1
#else
#define ARCH_ARM 0
#endif
#if defined(__x86_64__) || defined(_M_X64)
#define ARCH_X86_64 1
#else
#define ARCH_X86_64 0
#endif
#if defined(__i386__) || defined(_M_IX86)
#define ARCH_X86_32 1
#else
#define ARCH_X86_32 0
#endif
#define ARCH_X86 (ARCH_X86_64 || ARCH_X86_32)
#define ARCH_LOONGARCH 0
#define ARCH_LOONGARCH32 0
#define ARCH_LOONGARCH64 0
#define ARCH_PPC64LE 0
#define ARCH_RISCV 0
#define ARCH_RV32 0
#define ARCH_RV64 0

#endif
