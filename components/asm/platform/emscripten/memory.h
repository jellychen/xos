/**
 * @file memory.h
 * @brief Disables native code for emscripten.
 */

#ifndef XOS_ASM_PLATFORM_EMSCRIPTEN_MEMORY_H
#define XOS_ASM_PLATFORM_EMSCRIPTEN_MEMORY_H

/*
 * WebAssembly linear memory cannot host native instructions.
 */
#include "../generic/memory.h"

#endif
