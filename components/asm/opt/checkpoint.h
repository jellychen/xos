/**
 * @file checkpoint.h
 * @brief Exposes intermediate programs only in builds configured for pass verification.
 */

#ifndef XOS_ASM_OPT_CHECKPOINT_H
#define XOS_ASM_OPT_CHECKPOINT_H

#if defined(XOS_ASM_VERIFY_PASSES)

#include "../instruction.h"

#include <span>

namespace XOS::ASM::Detail {

/**
 * @brief Names a complete transformation whose output can be executed independently.
 */
enum class Stage {
    /**
     * @brief Remove the suffix after the first unconditional exit.
     */
    TRIM,
    /**
     * @brief Replace private frame locations with register slots.
     */
    LOCALS,
    /**
     * @brief Combine adjacent scalar stores into vector expressions.
     */
    PACK,
    /**
     * @brief Propagate constants across reachable control-flow edges.
     */
    CONSTANTS,
    /**
     * @brief Forward memory values within one block.
     */
    MEMORY,
    /**
     * @brief Simplify a vector expression or forward a whole group.
     */
    VECTOR,
    /**
     * @brief Replace copied scalar operands.
     */
    COPIES,
    /**
     * @brief Resolve a branch with a known predicate.
     */
    PREDICATE,
    /**
     * @brief Cancel inverse operations and redundant extensions.
     */
    COMBINE,
    /**
     * @brief Fold an integer expression.
     */
    FOLD,
    /**
     * @brief Select a cheaper target operation.
     */
    STRENGTH,
    /**
     * @brief Reuse a previously computed integer value.
     */
    REUSE,
    /**
     * @brief Complete one local simplification round.
     */
    SIMPLIFY,
    /**
     * @brief Remove dead definitions without a control-flow graph.
     */
    ELIMINATE,
    /**
     * @brief Remove branches to the next instruction.
     */
    FALLTHROUGH,
    /**
     * @brief Prune unreachable or dead definitions after solving graph liveness.
     */
    PRUNE,
    /**
     * @brief Move loop-invariant computations ahead of the loop header.
     */
    HOIST,
    /**
     * @brief Compact slots and relocate jump indices.
     */
    COMPACT,
    /**
     * @brief Remove a redundant structural exit.
     */
    EXIT,
    /**
     * @brief Reassign scalar lifetimes and select division operands.
     */
    REGISTERS,
    /**
     * @brief Select the physical return slot.
     */
    RESULT
};

/**
 * @brief Bounds interpreter replays and optionally counts executed operations.
 * @details A null counter array disables coverage accounting after the original run.
 */
struct ExecutionProbe {
    /**
     * @brief Remaining instruction budget and borrowed array indexed by public opcode.
     */
    std::size_t remaining_ = 0;
    Word*       counts_    = nullptr;
};

/**
 * @brief Active replay on the current test thread, null during ordinary evaluation.
 */
inline thread_local ExecutionProbe* probe = nullptr;

/**
 * @brief Observes a borrowed snapshot and optional branch map before further mutations.
 * @details Each benchmark worker installs its own observer for a single compilation.
 * Neither instruction storage nor jump indices may be retained by the observer.
 */
using Observer = void(Stage, std::span<const Instruction>, const std::size_t*) noexcept;
inline thread_local Observer* observer = nullptr;

/**
 * @brief Reports an independently executable pass result to the current worker.
 * @param stage Transformation that has just finished.
 * @param program Borrowed instructions valid until the observer returns.
 * @param targets Current jump destinations, or null for local expression rewrites.
 */
inline void Checkpoint(
    Stage                        stage,
    std::span<const Instruction> program,
    const std::size_t*           targets = nullptr) noexcept {
    if (observer) {
        observer(stage, program, targets);
    }
}

}

/*
 * A normal build must not allocate observer state or evaluate trace arguments.
 */
#define XOS_ASM_CHECKPOINT(stage, ...) Checkpoint(Stage::stage, __VA_ARGS__)
#define XOS_ASM_REWRITE(stage) record(Stage::stage)
#else
#define XOS_ASM_CHECKPOINT(stage, ...) ((void)0)
#define XOS_ASM_REWRITE(stage) ((void)0)
#endif

#endif
