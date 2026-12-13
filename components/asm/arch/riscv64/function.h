/**
 * @file function.h
 * @brief Selects the RV64 register calling convention.
 */

#ifndef XOS_ASM_ARCH_RISCV64_FUNCTION_H
#define XOS_ASM_ARCH_RISCV64_FUNCTION_H

namespace XOS::ASM::Detail {

/**
 * @brief Bytes per physical integer register.
 */
inline constexpr unsigned kXlen = 8;

}

#include "../riscv-function.h"

#endif
