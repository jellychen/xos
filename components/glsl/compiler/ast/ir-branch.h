/**
 * @file ir-branch.h
 * @brief Case/default, break, continue, return, discard and ray flow; optional child uses
 * EXPRESSION.
 */

#ifndef GLSL_IR_BRANCH_H
#define GLSL_IR_BRANCH_H

#include "ir-node.h"
#include "ir-operator-kind.h"

namespace GLSL {

/**
 * @brief Case/default, break, continue, return, discard and ray flow; optional child uses
 * EXPRESSION.
 *
 * @par GLSL examples
 * @code{.glsl}
 * return gain * x;
 * case 2:
 *     break;
 * default:
 *     discard;
 * @endcode
 * The return and the case label carry an EXPRESSION child. The other labels and jumps shown here
 * have an empty child list. flow_op_ distinguishes the branch or label semantics.
 */
class IrBranch final : public IrNode {
public:

    /**
     * @brief Concrete family tag used by IrNode::As.
     */
    static constexpr IrNodeKind KIND = IrNodeKind::BRANCH;

    /**
     * @brief Initializes a detached node with deterministic semantic defaults.
     */
    IrBranch() noexcept : IrNode(KIND) {
    }

    /**
     * @brief Exact upstream branch operation; return-without-value and default have no expression.
     */
    IrOperatorKind flow_op_ = IrOperatorKind::EOpNull;
};

}  // namespace GLSL

#endif
