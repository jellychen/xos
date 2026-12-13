/**
 * @file compiler.h
 * @brief Compiles register programs and provides a portable reference evaluator.
 */

#ifndef XOS_ASM_COMPILER_H
#define XOS_ASM_COMPILER_H

#include "asm.h"
#include "instruction.h"
#include "opt/optimizer.h"

namespace XOS::ASM {

/**
 * @brief Compiles a trusted program to an immutable native function.
 * @param program Instructions borrowed during compilation, ending in RETURN or TAIL_CALL.
 * @param level Per-compilation optimization policy. The input remains unchanged.
 * @return Owner of an Entry<NativeFunction>() or a failure status.
 * @details All pointer operands must address valid storage. Atomic addresses must be
 * aligned. Call targets must have the NativeFunction ABI and must not throw. No pointer
 * into the current local frame may escape a return or tail call.
 */
[[nodiscard]] Code CompileFunction(
    std::span<const Instruction> program,
    Optimization                 level = Optimization::NONE) noexcept;

/**
 * @brief Compiles a literal list with the same requirements as the span overload.
 * @param program Complete trusted function.
 * @param level Per-compilation optimization policy.
 * @return Executable owner or a failure status.
 */
[[nodiscard]] Code CompileFunction(
    std::initializer_list<Instruction> program,
    Optimization                       level = Optimization::NONE) noexcept;

/**
 * @brief Executes the same instructions without allocating executable memory.
 * @param program Trusted function with the same preconditions as CompileFunction.
 * @param arguments Up to four incoming word values, missing values default to zero.
 * @param result Receives the return word only after successful execution.
 * @return READY on successful return or a validation or allocation error.
 */
[[nodiscard]] Status Evaluate(
    std::span<const Instruction> program,
    std::span<const Word>        arguments,
    Word&                        result) noexcept;

}

#endif
