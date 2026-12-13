/**
 * @file memory.h
 * @brief Disables native code for tvos.
 */

#ifndef XOS_ASM_PLATFORM_TVOS_MEMORY_H
#define XOS_ASM_PLATFORM_TVOS_MEMORY_H

/*
 * This Apple target has no unrestricted executable mapping backend.
 */
#include "../generic/memory.h"

#endif
