/**
 * @file ir-selection.h
 * @brief If or conditional expression; children use CONDITION, TRUE_BLOCK and optional FALSE_BLOCK.
 */

#ifndef GLSL_IR_SELECTION_H
#define GLSL_IR_SELECTION_H

#include "ir-typed.h"

namespace GLSL {

/**
 * @brief If or conditional expression; children use CONDITION, TRUE_BLOCK and optional FALSE_BLOCK.
 *
 * @par GLSL examples
 * @code{.glsl}
 * if (enabled) { lift(); } else { lower(); }
 * enabled ? activeColor : fallbackColor
 * @endcode
 * CONDITION stores enabled in both cases. The if-statement's arms are statement subtrees, while
 * the conditional expression's arms are typed expressions. FALSE_BLOCK is absent for an if
 * without an else clause.
 */
class IrSelection final : public IrTyped {
public:

    /**
     * @brief Concrete family tag used by IrNode::As.
     */
    static constexpr IrNodeKind KIND = IrNodeKind::SELECTION;

    /**
     * @brief Initializes a detached node with deterministic semantic defaults.
     */
    IrSelection() noexcept : IrTyped(KIND) {
    }

    /**
     * @brief Whether only the selected arm is evaluated; retains the upstream HLSL distinction.
     */
    bool short_circuit_ = true;

    /**
     * @brief Requests flattened control flow.
     */
    bool flatten_ = false;

    /**
     * @brief Requests preserved conditional control flow.
     */
    bool dont_flatten_ = false;
};

}  // namespace GLSL

#endif
