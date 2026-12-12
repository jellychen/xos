/**
 * @file opt-optimizer.h
 * @brief Runs AST passes in caller-specified order without owning a tree or pass list.
 */

#ifndef GLSL_OPT_OPTIMIZER_H
#define GLSL_OPT_OPTIMIZER_H

#include <cstddef>
#include <initializer_list>

namespace GLSL {

class IrArena;
class IrNode;
class OptPass;

/**
 * @brief Stateless dispatcher for configurable, in-place AST pipelines.
 *
 * Pipelines use no global mutable state. Independent trees can be optimized concurrently.
 * A pass instance shared across workers must allow concurrent const Run calls.
 */
class Optimizer final {
public:

    /**
     * @brief Runs each configured pass once in the order provided.
     * @param root Mutable detached AST root, or null for a no-op.
     * @param arena Pool used for all allocations by the pipeline.
     * @param passes Borrowed array of passes. A null entry is skipped.
     * @param count Number of entries. The array may be null when this is zero.
     * @return Root from the last executed pass, or null if a pass removes it.
     */
    [[nodiscard]] IrNode*
    Run(IrNode* root, IrArena& arena, const OptPass* const* passes, std::size_t count) const;

    /**
     * @brief Runs a short explicit pass list without reserving pipeline storage.
     * @param root Mutable detached AST root, or null.
     * @param arena Pool used by the listed passes.
     * @param passes Passes to execute, in order.
     * @return Root after the last executed pass.
     */
    [[nodiscard]] IrNode*
    Run(IrNode* root, IrArena& arena, std::initializer_list<const OptPass*> passes) const;

    /**
     * @brief Folds constant conditions and removes unreachable statements.
     * @param root Mutable detached AST root, or null.
     * @param arena Pool used for replacement nodes.
     * @return Optimized root.
     */
    [[nodiscard]] IrNode* Run(IrNode* root, IrArena& arena) const;
};

}

#endif
