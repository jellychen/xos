/**
 * @file ir-switch.h
 * @brief Switch children use CONDITION and BODY; body sequence retains case/default and
 * fallthrough.
 */

#ifndef GLSL_IR_SWITCH_H
#define GLSL_IR_SWITCH_H

#include "ir-node.h"

namespace GLSL {

/**
 * @brief Switch children use CONDITION and BODY; body sequence retains case/default and
 * fallthrough.
 *
 * @par GLSL example
 * @code{.glsl}
 * switch (mode) {
 *     case 0: gain = 1.0; break;
 *     default: gain = 0.0;
 * }
 * @endcode
 * The selector mode is CONDITION. BODY is an IrAggregate whose ordered children include the
 * IrBranch case and default labels, their statements and the explicit break.
 */
class IrSwitch final : public IrNode {
public:

    /**
     * @brief Concrete family tag used by IrNode::As.
     */
    static constexpr IrNodeKind KIND = IrNodeKind::SWITCH;

    /**
     * @brief Initializes a detached node with deterministic semantic defaults.
     */
    IrSwitch() noexcept : IrNode(KIND) {
    }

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
