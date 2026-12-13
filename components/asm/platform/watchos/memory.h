/**
 * @file memory.h
 * @brief Disables native code for watchos.
 */

#ifndef XOS_ASM_PLATFORM_WATCHOS_MEMORY_H
#define XOS_ASM_PLATFORM_WATCHOS_MEMORY_H

/*
 * This Apple target has no unrestricted executable mapping backend.
 */
#include "../generic/memory.h"

#endif
