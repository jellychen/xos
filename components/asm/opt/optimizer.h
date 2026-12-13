/**
 * @file optimizer.h
 * @brief Exposes the compiler's portable passes for inspection and reuse by Evaluate.
 */

#ifndef XOS_ASM_OPT_OPTIMIZER_H
#define XOS_ASM_OPT_OPTIMIZER_H

#include "../instruction.h"
#include "optimization.h"

#include <span>

namespace XOS::ASM {

/**
 * @brief Validates and rewrites a caller-owned instruction array without executing it.
 * @param program Mutable storage. The unused suffix is unspecified after success.
 * @param level Explicit optimization policy. NONE performs validation only.
 * @return Borrowed prefix with the updated length, or empty on invalid input or allocation
 * failure. On failure the input remains unchanged.
 */
[[nodiscard]] std::span<Instruction> OptimizeInPlace(
    std::span<Instruction> program,
    Optimization           level = Optimization::NONE) noexcept;

}

#endif
