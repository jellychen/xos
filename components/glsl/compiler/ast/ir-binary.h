/**
 * @file ir-binary.h
 * @brief Binary operator; syntax children use distinct LEFT and RIGHT roles.
 */

#ifndef GLSL_IR_BINARY_H
#define GLSL_IR_BINARY_H

#include "ir-operator.h"

namespace GLSL {

/**
 * @brief Binary operator; syntax children use distinct LEFT and RIGHT roles.
 *
 * @par GLSL examples
 * @code{.glsl}
 * result = a + b;
 * samples[index];
 * material.roughness;
 * @endcode
 * The assignment has result on LEFT and an EOpAdd node on RIGHT. The subscript has samples on
 * LEFT and index on RIGHT. A structure member access has the base object on LEFT and the resolved
 * member index on RIGHT.
 */
class IrBinary final : public IrOperator {
public:

    /**
     * @brief Concrete family tag used by IrNode::As.
     */
    static constexpr IrNodeKind KIND = IrNodeKind::BINARY;

    /**
     * @brief Initializes a detached node with deterministic semantic defaults.
     * @param op Exact upstream operation retained without normalization.
     */
    explicit IrBinary(IrOperatorKind op = IrOperatorKind::EOpNull) noexcept : IrOperator(KIND, op) {
    }
};

}  // namespace GLSL

#endif
