/**
 * @file validation.h
 * @brief Shares original-program validation between compilation and inspection.
 */

#ifndef XOS_ASM_VALIDATION_H
#define XOS_ASM_VALIDATION_H

#include "asm.h"
#include "instruction.h"

#include <memory>

namespace XOS::ASM::Detail {

/**
 * @brief Validates operands, labels and control transfers before rewriting or execution.
 * @param program Unmodified borrowed instructions.
 * @param targets Initially empty owner receiving jump indices for labeled programs.
 * @return READY or a failure before any execution.
 */
[[nodiscard]] Status ValidateProgram(
    std::span<const Instruction>    program,
    std::unique_ptr<std::size_t[]>& targets) noexcept;

}

#endif
