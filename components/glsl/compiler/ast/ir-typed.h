/**
 * @file ir-typed.h
 * @brief Defines the common complete type payload of expression nodes.
 */

#ifndef GLSL_IR_TYPED_H
#define GLSL_IR_TYPED_H

#include "ir-node.h"
#include "ir-type.h"

namespace GLSL {

/**
 * @brief Corresponds to TIntermTyped; type graph references remain caller-owned.
 *
 * @par GLSL examples
 * In `vec3 position`, the symbol stores a three-component floating-point type. An expression
 * `position.xy` produces a two-component type on the member access, and a folded
 * `vec2(1.0, 2.0)` stores that shape on the resulting constant.
 */
class IrTyped : public IrNode {
public:

    /**
     * @brief Complete result type, including qualifiers and extension payloads.
     */
    IrType type_ = {};

protected:

    /**
     * @brief Creates a typed node with the upstream family-specific default basic type.
     * @param kind Concrete IR family.
     * @param basic Default scalar type before semantic analysis assigns the complete type.
     */
    IrTyped(IrNodeKind kind, IrBasicType basic = IrBasicType::EbtVoid) noexcept : IrNode(kind) {
        type_.basic_type_ = basic;
    }

    /**
     * @brief Copies the type payload while retaining the identities of borrowed graph objects.
     * @param kind Concrete IR family.
     * @param type Type and qualifiers to copy.
     */
    IrTyped(IrNodeKind kind, const IrType& type) noexcept : IrNode(kind), type_(type) {
    }

    /**
     * @brief Prevents deleting a derived node through the typed base.
     */
    ~IrTyped() = default;
};

}  // namespace GLSL

#endif
