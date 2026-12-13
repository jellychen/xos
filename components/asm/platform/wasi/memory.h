/**
 * @file memory.h
 * @brief Disables native code for wasi.
 */

#ifndef XOS_ASM_PLATFORM_WASI_MEMORY_H
#define XOS_ASM_PLATFORM_WASI_MEMORY_H

/*
 * WASI linear memory has no native function entry.
 */
#include "../generic/memory.h"

#endif
