/**
 * @file ir-operator.h
 * @brief Defines operator identity and independent operation precision.
 */

#ifndef GLSL_IR_OPERATOR_H
#define GLSL_IR_OPERATOR_H

#include "ir-operator-kind.h"
#include "ir-typed.h"

namespace GLSL {

/**
 * @brief Corresponds to TIntermOperator; retains every upstream operator, including extensions.
 *
 * @par GLSL examples
 * With runtime values, `-x` stores EOpNegative and `x + y` stores EOpAdd in op_. In ESSL, a call
 * such as `texture(tex, uv)` can carry one precision for evaluating the operation and a different
 * precision for its result. operation_precision_ and type_ retain those two values.
 */
class IrOperator : public IrTyped {
public:

    /**
     * @brief Exact operation; guard markers and distinct conversion/constructor forms are
     * preserved.
     */
    IrOperatorKind op_ = IrOperatorKind::EOpNull;

    /**
     * @brief EpqNone means use type_.qualifier_.precision_ as the effective operation precision.
     */
    IrPrecisionQualifier operation_precision_ = IrPrecisionQualifier::EpqNone;

    /**
     * @brief Returns the explicit operation precision or its result-type fallback.
     * @return Effective operation precision, including EpqNone when neither type specifies one.
     */
    IrPrecisionQualifier GetOperationPrecision() const noexcept {
        return operation_precision_ == IrPrecisionQualifier::EpqNone ? type_.qualifier_.precision_
                                                                     : operation_precision_;
    }

protected:

    /**
     * @brief Initializes a concrete operator family with glslang's default float result type.
     * @param kind Concrete operator family tag.
     * @param op Exact upstream operation.
     */
    IrOperator(IrNodeKind kind, IrOperatorKind op) noexcept
        : IrTyped(kind, IrBasicType::EbtFloat), op_(op) {
    }

    /**
     * @brief Prevents deletion through the nonvirtual operator base.
     */
    ~IrOperator() = default;
};

}  // namespace GLSL

#endif
