/**
 * @file types.h
 * @brief Freestanding compatibility driver scalar types.
 */

#ifndef MINIOS_COMPAT_DRIVER_TYPES_H
#define MINIOS_COMPAT_DRIVER_TYPES_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

typedef uint8_t   u8;
typedef uint16_t  u16;
typedef uint32_t  u32;
typedef uint64_t  u64;
typedef int8_t    s8;
typedef int16_t   s16;
typedef int32_t   s32;
typedef int64_t   s64;
typedef uintptr_t resource_size_t;
typedef unsigned  gfp_t;
typedef uint64_t  dma_addr_t;

#define __iomem
#ifdef __cplusplus
#define MINIOS_DRIVER_API extern "C"
#else
#define MINIOS_DRIVER_API extern
#endif

#endif
