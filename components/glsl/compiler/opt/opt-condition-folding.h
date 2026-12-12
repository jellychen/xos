/**
 * @file opt-condition-folding.h
 * @brief Simplifies selections and loops with literal Boolean conditions.
 */

#ifndef GLSL_OPT_CONDITION_FOLDING_H
#define GLSL_OPT_CONDITION_FOLDING_H

#include "opt-pass.h"

namespace GLSL {

/**
 * @brief Simplifies selections and loops with literal Boolean conditions.
 */
class OptConditionFolding final : public OptPass {
public:

    /**
     * @brief Transforms eligible nodes in the supplied tree.
     * @param root Mutable detached AST root.
     * @param arena Pool owning any replacement nodes.
     * @return Root after the transformation.
     */
    [[nodiscard]] IrNode* Run(IrNode& root, IrArena& arena) const override;
};

}

#endif
