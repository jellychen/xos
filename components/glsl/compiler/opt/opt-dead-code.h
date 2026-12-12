/**
 * @file opt-dead-code.h
 * @brief Removes statements that cannot execute after unconditional exits.
 */

#ifndef GLSL_OPT_DEAD_CODE_H
#define GLSL_OPT_DEAD_CODE_H

#include "opt-pass.h"

namespace GLSL {

/**
 * @brief Removes statements that cannot execute after unconditional exits.
 */
class OptDeadCode final : public OptPass {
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
