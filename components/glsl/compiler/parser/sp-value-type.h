/**
 * @file sp-value-type.h
 * @brief Compares value types and measures their flattened constant representation.
 */

#ifndef GLSL_SP_VALUE_TYPE_H
#define GLSL_SP_VALUE_TYPE_H

#include "../ast/ir-type.h"
#include "../ast/ir-value-type.h"
#include <cstddef>

namespace GLSL {

/**
 * @brief Tests exact value-type identity independently of storage and precision.
 * @param argument Given value type.
 * @param expected Required value type.
 * @return Whether an overload or initializer can use this value without conversion.
 */
inline bool SpSameValueType(const IrType& argument, const IrType& expected) noexcept {
    return argument.basic_type_ != IrBasicType::EbtVoid && IrSameValueType(argument, expected);
}

/**
 * @brief Determines whether assignment promotion retains an existing precise result qualifier.
 * @param value Converted right operand before backward dataflow propagation.
 * @return Whether the result copies the qualifier from an ordinary vector or matrix.
 */
inline bool SpAssignmentNoContraction(const IrType& value) noexcept {
    return value.qualifier_.no_contraction_ && value.array_sizes_ == nullptr &&
           !value.coopmat_nv_ && !value.coopmat_khr_ && !value.coopvec_nv_ &&
           (value.vector_size_ > 1 || value.vector1_ || value.matrix_cols_ != 0);
}

/**
 * @brief Counts flattened scalar components of a sized aggregate.
 * @param type Value type before flattening.
 * @return Size of the constant payload, or zero when the type has no known representation.
 */
std::size_t SpConstantComponents(const IrType& type) noexcept;

/**
 * @brief Checks whether a specialization operand can propagate through a binary operation.
 * @param left Qualifier of the left operand.
 * @param right Qualifier of the right operand.
 * @return Whether one operand specializes and both operands are constant.
 */
inline bool SpSpecializationPair(const IrQualifier& left, const IrQualifier& right) noexcept {
    using S = IrStorageQualifier;
    return (left.spec_constant_ && (right.spec_constant_ || right.storage_ == S::EvqConst)) ||
           (right.spec_constant_ && left.storage_ == S::EvqConst);
}

/**
 * @brief Recognizes Boolean and integer components for specialization operations.
 * @param basic Scalar component of an operand.
 * @return Whether the component can participate in specialization arithmetic.
 */
inline bool SpSpecializationInteger(IrBasicType basic) noexcept {
    using B = IrBasicType;
    return (basic >= B::EbtInt8 && basic <= B::EbtUint64) || basic == B::EbtBool;
}

}

#endif
