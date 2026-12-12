/**
 * @file ir-unary.h
 * @brief Unary operator; its syntax child uses the OPERAND role.
 */

#ifndef GLSL_IR_UNARY_H
#define GLSL_IR_UNARY_H

#include "ir-operator.h"
#include "ir-spirv.h"

namespace GLSL {

/**
 * @brief Unary operator; its syntax child uses the OPERAND role.
 *
 * @par GLSL examples
 * @code{.glsl}
 * -offset
 * ++index
 * counter--
 * @endcode
 * The three operands are offset, index and counter. op_ distinguishes negation, pre-increment
 * and post-decrement while each expression uses the same OPERAND role.
 */
class IrUnary final : public IrOperator {
public:

    /**
     * @brief Concrete family tag used by IrNode::As.
     */
    static constexpr IrNodeKind KIND = IrNodeKind::UNARY;

    /**
     * @brief Initializes a detached node with deterministic semantic defaults.
     * @param op Exact upstream operation retained without normalization.
     */
    explicit IrUnary(IrOperatorKind op = IrOperatorKind::EOpNull) noexcept : IrOperator(KIND, op) {
    }

    /**
     * @brief Explicit SPIR-V intrinsic instruction payload.
     */
    IrSpirvInstruction spirv_inst_ = {};
};

}  // namespace GLSL

#endif
