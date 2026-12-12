/**
 * @file ir-constant-union.h
 * @brief Flattened scalar, vector, matrix, array or structure constant; no syntax children.
 */

#ifndef GLSL_IR_CONSTANT_UNION_H
#define GLSL_IR_CONSTANT_UNION_H

#include "ir-constant.h"
#include "ir-typed.h"

namespace GLSL {

/**
 * @brief Flattened scalar, vector, matrix, array or structure constant; no syntax children.
 *
 * @par GLSL examples
 * @code{.glsl}
 * 42
 * 2 + 3
 * vec3(1.0, 2.0, 3.0)
 * @endcode
 * The literal 42 stores one component. Constant folding can store 2 + 3 as one component with
 * value 5 and vec3(1.0, 2.0, 3.0) as three components. const_array_ holds the values, and type_
 * holds their aggregate shape and qualifiers. The components are payload entries, so this node is
 * a leaf in the syntax tree.
 */
class IrConstantUnion final : public IrTyped {
public:

    /**
     * @brief Concrete family tag used by IrNode::As.
     */
    static constexpr IrNodeKind KIND = IrNodeKind::CONSTANT_UNION;

    /**
     * @brief Initializes a detached node with deterministic semantic defaults.
     */
    IrConstantUnion() noexcept : IrTyped(KIND) {
    }

    /**
     * @brief Creates a folded constant with an exact type and a shared flattened payload.
     * @param values Scalar components in upstream flattening order.
     * @param type Result type, which can distinguish floats with the same scalar storage type.
     */
    IrConstantUnion(const IrConstantArray& values, const IrType& type) noexcept
        : IrTyped(KIND, type), const_array_(values) {
    }

    /**
     * @brief Exact flattened component sequence; each component retains its basic type.
     */
    const IrConstantArray const_array_ = {};

    /**
     * @brief True for a source literal, false for a folded expression.
     */
    bool literal_ = false;
};

}  // namespace GLSL

#endif
