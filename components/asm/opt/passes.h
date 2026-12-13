/**
 * @file passes.h
 * @brief Declares internal passes over validated register programs.
 */

#ifndef XOS_ASM_OPT_PASSES_H
#define XOS_ASM_OPT_PASSES_H

#include "../asm.h"
#include "../instruction.h"

namespace XOS::ASM::Detail {

/**
 * @brief Folds integer values and simplifies instructions within single-entry regions.
 * @param program Validated slots. Removed instructions become NOP until final layout.
 * @param level Enabled policy.
 */
void Simplify(std::span<Instruction> program, Optimization level) noexcept;

/**
 * @brief Solves reachability and liveness across labels and loop back edges.
 * @param program Mutable validated slots containing labels.
 * @param targets Original resolved label positions.
 * @return READY or OUT_OF_MEMORY before any mutation.
 */
[[nodiscard]] Status OptimizeFlow(
    std::span<Instruction> program,
    const std::size_t*     targets) noexcept;

/**
 * @brief Runs the selected passes and compacts both instructions and branch indices.
 * @param program Validated mutable instructions, shortened to the surviving prefix.
 * @param targets Resolved branch indices, null for programs without labels.
 * @param level Valid enabled policy.
 * @return READY or OUT_OF_MEMORY before any mutation.
 */
[[nodiscard]] Status OptimizeValidated(
    std::span<Instruction>& program,
    std::size_t*            targets,
    Optimization            level) noexcept;

}

#endif
