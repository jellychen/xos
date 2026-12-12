/**
 * @file ir-method.h
 * @brief Unresolved method expression; the receiver syntax child uses OBJECT.
 */

#ifndef GLSL_IR_METHOD_H
#define GLSL_IR_METHOD_H

#include <string>
#include "ir-typed.h"

namespace GLSL {

/**
 * @brief Unresolved method expression; the receiver syntax child uses OBJECT.
 *
 * @par GLSL example
 * @code{.glsl}
 * samples.length()
 * @endcode
 * During call recognition, the method name is length and OBJECT is samples. Resolution can
 * replace the call with an IrConstantUnion for a known length or an EOpArrayLength unary node for
 * a runtime-sized array.
 */
class IrMethod final : public IrTyped {
public:

    /**
     * @brief Concrete family tag used by IrNode::As.
     */
    static constexpr IrNodeKind KIND = IrNodeKind::METHOD;

    /**
     * @brief Initializes a detached node with deterministic semantic defaults.
     */
    IrMethod() noexcept : IrTyped(KIND) {
    }

    /**
     * @brief Owned method name before call resolution.
     */
    std::string method_ = {};

    /**
     * @brief Preserves export/linkage classification.
     */
    IrLinkType link_type_ = IrLinkType::ELinkNone;
};

}  // namespace GLSL

#endif
