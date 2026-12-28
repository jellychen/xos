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
 * @brief Replaces nonescaping local storage with initially zero virtual registers.
 * @param program Mutable straight-line region with no external entry points.
 */
void PromoteLocals(std::span<Instruction> program) noexcept;

/**
 * @brief Eliminates repeated ordinary loads and forwards values from a matching store.
 * @param prior Earlier instructions within the function, borrowed during this lookup.
 * @param ins Current validated instruction rewritten in place when safe.
 */
void ForwardLoad(std::span<const Instruction> prior, Instruction& ins) noexcept;

/**
 * @brief Replaces four independent scalar expression trees by two loads, an ALU and a store.
 * @param program Validated straight-line program with stable instruction positions.
 */
void PackStores(std::span<Instruction> program) noexcept;

/**
 * @brief Folds integer values and simplifies instructions within single-entry regions.
 * @param program Validated slots. Removed instructions become NOP until final layout.
 * @param level Enabled policy.
 */
void Simplify(std::span<Instruction> program, Optimization level) noexcept;

/**
 * @brief Merge exact integer words along executable edges only.
 * @param program Validated mutable program rewritten after convergence.
 * @param targets Resolved branch destinations, null for straight-line programs.
 */
void PropagateConstants(std::span<Instruction> program, const std::size_t* targets) noexcept;

/**
 * @brief Solves reachability and liveness across labels and loop back edges.
 * @param program Mutable validated slots containing labels.
 * @param targets Original resolved label positions.
 * @return READY or OUT_OF_MEMORY before any mutation.
 */
[[nodiscard]] Status OptimizeFlow(std::span<Instruction> program, std::size_t* targets) noexcept;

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
