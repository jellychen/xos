/**
 * @file math.h
 * @brief Provide expression factories and arithmetic without explicit node construction.
 */

#ifndef PARALLIX_CORE_NODES_MATH_H
#define PARALLIX_CORE_NODES_MATH_H

#include "../ir/value.h"

namespace XOS::Parallix {

/**
 * @brief Record a binary32 or binary64 product and sum with a single rounding.
 * @param a Multiplicand.
 * @param b Multiplier.
 * @param addend Summand added to the exact product.
 * @return A fused scalar expression.
 * @throws std::logic_error For invalid types or recording scope.
 */
[[nodiscard]] Value Fma(Value a, Value b, Value addend);

/**
 * @brief Read the current logical thread index.
 * @return A u32 node.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value Tid();

/**
 * @brief Read the dynamic dispatch size.
 * @return A u32 node.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value Count();

/**
 * @brief Record a floating literal.
 * @param value Source operand.
 * @return An f32 node.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value Constant(float value);

/**
 * @brief Convert a binary16, bfloat16, binary64 or integer scalar to binary32.
 * @param value Source operand.
 * @return An f32 node.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value Float(Value value);

/**
 * @brief Compute an absolute value.
 * @param value Source operand.
 * @return An expression with the input data type.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value Abs(Value value);

/**
 * @brief Compute a square root.
 * @param value Source operand.
 * @return A scalar node in the input precision.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value Sqrt(Value value);

/**
 * @brief Compute the sine in radians.
 * @param value Source operand.
 * @return A scalar node in the input precision.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value Sin(Value value);

/**
 * @brief Compute the cosine in radians.
 * @param value Source operand.
 * @return A scalar node in the input precision.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value Cos(Value value);

namespace Detail {

/**
 * @brief Apply the native sign operation inside aggregate math and adjoint implementations.
 * @param value Component or intermediate used by a native routine.
 * @return Negated value with the IEEE sign bit toggled for f32, including both zeros.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value NativeNegate(Value value);

}  // namespace Detail

/**
 * @brief Negate a scalar by subtracting from positive zero, or flip aggregate component signs.
 * @param value Source operand.
 * @return An expression with the input data type.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value operator-(Value value);

/**
 * @brief Create initialized thread-local storage.
 * @param value Source operand.
 * @return A mutable local handle.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value Local(Value value);

/**
 * @brief Record the sum of two values.
 * @param left Left operand.
 * @param right Right operand.
 * @return An expression with the input data type.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value operator+(Value left, Value right);

/**
 * @brief Record the sum of two values.
 * @param left Left operand.
 * @param right Right operand.
 * @return A result in the expression precision.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value operator+(Value left, double right);

/**
 * @brief Record the sum of two values.
 * @param left Left operand.
 * @param right Right operand.
 * @return A result in the expression precision.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value operator+(double left, Value right);

/**
 * @brief Record the ordered difference.
 * @param left Left operand.
 * @param right Right operand.
 * @return An expression with the input data type.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value operator-(Value left, Value right);

/**
 * @brief Record the ordered difference.
 * @param left Left operand.
 * @param right Right operand.
 * @return A result in the expression precision.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value operator-(Value left, double right);

/**
 * @brief Record the ordered difference.
 * @param left Left operand.
 * @param right Right operand.
 * @return A result in the expression precision.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value operator-(double left, Value right);

/**
 * @brief Record the product of two values.
 * @param left Left operand.
 * @param right Right operand.
 * @return An expression with the input data type.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value operator*(Value left, Value right);

/**
 * @brief Record the product of two values.
 * @param left Left operand.
 * @param right Right operand.
 * @return A result in the expression precision.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value operator*(Value left, double right);

/**
 * @brief Record the product of two values.
 * @param left Left operand.
 * @param right Right operand.
 * @return A result in the expression precision.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value operator*(double left, Value right);

/**
 * @brief Record the floating quotient.
 * @param left Left operand.
 * @param right Right operand.
 * @return An expression with the input data type.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value operator/(Value left, Value right);

/**
 * @brief Record the floating quotient.
 * @param left Left operand.
 * @param right Right operand.
 * @return A result in the expression precision.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value operator/(Value left, double right);

/**
 * @brief Record the floating quotient.
 * @param left Left operand.
 * @param right Right operand.
 * @return A result in the expression precision.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value operator/(double left, Value right);

/**
 * @brief Record the smaller operand.
 * @param left Left operand.
 * @param right Right operand.
 * @return An expression with the input data type.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value Min(Value left, Value right);

/**
 * @brief Record the smaller operand.
 * @param left Left operand.
 * @param right Right operand.
 * @return A result in the expression precision.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value Min(Value left, double right);

/**
 * @brief Record the smaller operand.
 * @param left Left operand.
 * @param right Right operand.
 * @return A result in the expression precision.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value Min(double left, Value right);

/**
 * @brief Record the larger operand.
 * @param left Left operand.
 * @param right Right operand.
 * @return An expression with the input data type.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value Max(Value left, Value right);

/**
 * @brief Record the larger operand.
 * @param left Left operand.
 * @param right Right operand.
 * @return A result in the expression precision.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value Max(Value left, double right);

/**
 * @brief Record the larger operand.
 * @param left Left operand.
 * @param right Right operand.
 * @return A result in the expression precision.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value Max(double left, Value right);

/**
 * @brief Record the ordered less-than comparison.
 * @param left Left operand.
 * @param right Right operand.
 * @return A predicate node.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value operator<(Value left, Value right);

/**
 * @brief Record the ordered less-than comparison.
 * @param left Left operand.
 * @param right Right operand.
 * @return A predicate node.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value operator<(Value left, double right);

/**
 * @brief Record the ordered less-than comparison.
 * @param left Left operand.
 * @param right Right operand.
 * @return A predicate node.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value operator<(double left, Value right);

/**
 * @brief Record the ordered less-than-or-equal comparison.
 * @param left Left operand.
 * @param right Right operand.
 * @return A predicate node.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value operator<=(Value left, Value right);

/**
 * @brief Record the ordered less-than-or-equal comparison.
 * @param left Left operand.
 * @param right Right operand.
 * @return A predicate node.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value operator<=(Value left, double right);

/**
 * @brief Record the ordered less-than-or-equal comparison.
 * @param left Left operand.
 * @param right Right operand.
 * @return A predicate node.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value operator<=(double left, Value right);

/**
 * @brief Negate a predicate, integer or array presence test.
 * @param value Boolean, integer or array in the current scope.
 * @return True for false, zero or an absent array.
 * @throws std::logic_error For an invalid type or scope.
 */
[[nodiscard]] Value operator!(Value value);

/**
 * @brief Select between two already evaluated operands.
 * @param condition Boolean predicate or array whose storage is present.
 * @param yes Value when true.
 * @param no Value when false.
 * @return A typed expression or an independent snapshot of two compatible query handles.
 * @throws std::logic_error For an invalid scope, type or operation.
 */
[[nodiscard]] Value Select(Value condition, Value yes, Value no);

}  // namespace XOS::Parallix

#endif
