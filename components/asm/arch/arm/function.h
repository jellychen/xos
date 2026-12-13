/**
 * @file function.h
 * @brief Selects the arm register calling convention.
 */

#ifndef XOS_ASM_ARCH_ARM_FUNCTION_H
#define XOS_ASM_ARCH_ARM_FUNCTION_H

namespace XOS::ASM::Detail {

/**
 * @brief Selects Thumb-2 halfword encoding for the shared AAPCS32 emitter.
 */
inline constexpr bool kThumb = false;

}

#include "../arm-function.h"

#endif
