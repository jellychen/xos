/**
 * @file function.h
 * @brief Selects the RV32 register calling convention.
 */

#ifndef XOS_ASM_ARCH_RISCV32_FUNCTION_H
#define XOS_ASM_ARCH_RISCV32_FUNCTION_H

namespace XOS::ASM::Detail {

/**
 * @brief Bytes per physical integer register.
 */
inline constexpr unsigned kXlen = 4;

}

#include "../riscv-function.h"

#endif
