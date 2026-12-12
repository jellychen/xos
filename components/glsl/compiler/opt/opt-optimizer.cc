/**
 * @file opt-optimizer.cc
 * @brief Dispatches configured passes and provides the default optimization order.
 */

#include "opt-optimizer.h"
#include "opt-condition-folding.h"
#include "opt-dead-code.h"

namespace GLSL {

/**
 * @brief Feeds each pass the mutable root returned by its predecessor.
 * @param root Initial tree, or null.
 * @param arena Shared tree allocator.
 * @param passes Borrowed pass pointers.
 * @param count Number of entries in the list.
 * @return Final root, or null when no tree remains.
 */
IrNode* Optimizer::Run(
    IrNode*               root,
    IrArena&              arena,
    const OptPass* const* passes,
    std::size_t           count) const {
    for (std::size_t i = 0; i < count && root != nullptr; ++i) {
        if (passes[i] != nullptr) {
            root = passes[i]->Run(*root, arena);
        }
    }

    return root;
}

/**
 * @brief Adapts an initializer list to the borrowed pass-array entry point.
 * @param root Tree to optimize.
 * @param arena Shared tree allocator.
 * @param passes Ordered pass list.
 * @return Root produced by the pipeline.
 */
IrNode* Optimizer::Run(IrNode* root, IrArena& arena, std::initializer_list<const OptPass*> passes)
    const {
    return Run(root, arena, passes.begin(), passes.size());
}

/**
 * @brief Folds constant conditions before removing unreachable statements.
 * @param root Tree to optimize.
 * @param arena Shared tree allocator.
 * @return Root produced by the default pipeline.
 */
IrNode* Optimizer::Run(IrNode* root, IrArena& arena) const {
    const OptConditionFolding fold;
    const OptDeadCode         prune;
    return Run(root, arena, {&fold, &prune});
}

}
