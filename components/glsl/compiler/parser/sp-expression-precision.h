/**
 * @file sp-expression-precision.h
 * @brief Shares precision rules used by typed expression productions.
 */

#ifndef GLSL_SP_EXPRESSION_PRECISION_H
#define GLSL_SP_EXPRESSION_PRECISION_H

#include "../ast/ir-operator-kind.h"
#include "../ast/ir-sampler.h"
#include "../ast/ir-semantic-kind.h"

namespace GLSL {

class IrTyped;
class IrAggregate;

/**
 * @brief Returns the initial ESSL precision for an opaque sampler shape.
 * @param sampler Sampled scalar type and resource traits.
 * @return Low precision for the predefined 2D, cube and external sampler classes.
 */
constexpr IrPrecisionQualifier SpEsslSamplerPrecision(const IrSampler& sampler) noexcept {
    using B = IrBasicType;
    using D = IrSamplerDim;
    using P = IrPrecisionQualifier;
    return sampler.type_ == B::EbtFloat &&
                   (sampler.dim_ == D::Esd2D ||
                    (sampler.dim_ == D::EsdCube && !sampler.external_)) &&
                   !sampler.arrayed_ && !sampler.shadow_ && !sampler.ms_ && !sampler.image_
               ? P::EpqLow
               : P::EpqNone;
}

/**
 * @brief Tests which scalar families infer precision for core arithmetic operations.
 * @param basic Component type of an operand or result.
 * @return Whether glslang applies its ordinary numeric precision rule.
 */
constexpr bool SpInfersNumericPrecision(IrBasicType basic) noexcept {
    using B = IrBasicType;
    return basic == B::EbtFloat || basic == B::EbtInt || basic == B::EbtUint;
}

/**
 * @brief Detects shifts whose result uses the left qualifier alone.
 * @param operation Resolved binary operator.
 * @return Whether the count has no influence on result precision.
 */
constexpr bool SpUsesLeftShiftPrecision(IrOperatorKind operation) noexcept {
    return operation == IrOperatorKind::EOpLeftShift || operation == IrOperatorKind::EOpRightShift;
}

/**
 * @brief Fills unqualified numeric expressions reachable from one use of a value.
 * @param value Expression detached or attached at the active use site.
 * @param precision Qualifier supplied by the operation or return context.
 */
void SpPropagatePrecision(IrTyped& value, IrPrecisionQualifier precision) noexcept;

/**
 * @brief Resolves argument precision on a numeric constructor that survives constant folding.
 * @param call Constructor with its final arguments after conversion and folding.
 */
void SpResolveConstructorPrecision(IrAggregate& call) noexcept;

/**
 * @brief Reapplies the unary precision rule when used as a constructor component.
 * @param value Converted component, which may itself already be a unary expression.
 */
void SpUpdateUnaryPrecision(IrTyped& value) noexcept;

/**
 * @brief Sets the formal precision declared by a native built-in prototype.
 * @param call Built-in operator selected by overload resolution.
 * @param essl Whether the selected prototype uses ESSL qualifiers.
 */
void SpSetBuiltinPrototypePrecision(IrAggregate& call, bool essl) noexcept;

/**
 * @brief Computes operation and result precision for a non-folded built-in call.
 * @param call Resolved built-in with its formal precision and converted arguments.
 */
void SpResolveBuiltinPrecision(IrAggregate& call) noexcept;

/**
 * @brief Resolves a binary operation's result precision and fills unqualified operands.
 * @param basic Component type of the result after promotion.
 * @param operation Resolved binary operator.
 * @param left Left operand's qualifier.
 * @param right Right operand, available for context-dependent propagation.
 * @param left_value Optional executable left operand. A declaration has only a qualifier.
 * @return Effective precision of the binary expression.
 */
IrPrecisionQualifier SpResolveBinaryPrecision(
    IrBasicType          basic,
    IrOperatorKind       operation,
    IrPrecisionQualifier left,
    IrTyped&             right,
    IrTyped*             left_value = nullptr) noexcept;

}

#endif
