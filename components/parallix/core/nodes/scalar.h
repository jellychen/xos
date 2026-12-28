/**
 * @file scalar.h
 * @brief Extend portable floating expressions with scalar functions and Warp rounding rules.
 */

#ifndef PARALLIX_CORE_NODES_SCALAR_H
#define PARALLIX_CORE_NODES_SCALAR_H

#include "math.h"

namespace XOS::Parallix {

/**
 * @brief Compute a truncated binary32 remainder without forming a floating quotient.
 * @param x Binary32 dividend.
 * @param y Binary32 divisor.
 * @return Remainder with the sign of x, or a quiet NaN for an invalid operation.
 * @throws std::logic_error For non-binary32 or inaccessible operands.
 */
[[nodiscard]] Value Fmod(Value x, Value y);

/**
 * @brief Discard the fractional part toward zero.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Trunc(Value value);

/**
 * @brief Round toward negative infinity.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Floor(Value value);

/**
 * @brief Round toward positive infinity.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Ceil(Value value);

/**
 * @brief Compute the tangent in radians.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Tan(Value value);

/**
 * @brief Compute the inverse sine in radians for inputs in [-1, 1].
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Asin(Value value);

/**
 * @brief Compute the inverse cosine in radians for inputs in [-1, 1].
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Acos(Value value);

/**
 * @brief Compute the inverse tangent in radians.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Atan(Value value);

/**
 * @brief Compute the hyperbolic sine.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Sinh(Value value);

/**
 * @brief Compute the hyperbolic cosine.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Cosh(Value value);

/**
 * @brief Compute the hyperbolic tangent.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Tanh(Value value);

/**
 * @brief Compute the polar angle in radians with the vertical coordinate first.
 * @param y Vertical coordinate.
 * @param x Horizontal coordinate.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Atan2(Value y, Value x);

/**
 * @brief Compute the polar angle in radians with the vertical coordinate first.
 * @param y Vertical coordinate.
 * @param x Horizontal coordinate.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Atan2(double y, Value x);

/**
 * @brief Compute the polar angle in radians with the vertical coordinate first.
 * @param y Vertical coordinate.
 * @param x Horizontal coordinate.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Atan2(Value y, double x);

/**
 * @brief Raise a positive base to a real power.
 * @param base Positive base for portable results.
 * @param exponent Real exponent.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Pow(Value base, Value exponent);

/**
 * @brief Raise a positive base to a real power.
 * @param base Positive base for portable results.
 * @param exponent Real exponent.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Pow(double base, Value exponent);

/**
 * @brief Raise a positive base to a real power.
 * @param base Positive base for portable results.
 * @param exponent Real exponent.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Pow(Value base, double exponent);

/**
 * @brief Compute the natural exponential.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Exp(Value value);

/**
 * @brief Compute the natural logarithm of a positive value.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Log(Value value);

/**
 * @brief Compute the base-two logarithm of a positive value.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Log2(Value value);

/**
 * @brief Compute the base-ten logarithm of a positive value.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Log10(Value value);

/**
 * @brief Convert degrees to radians.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Radians(Value value);

/**
 * @brief Convert radians to degrees.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Degrees(Value value);

/**
 * @brief Extract the signed fractional part using truncation.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Frac(Value value);

/**
 * @brief Return negative one for negative inputs and positive one otherwise.
 * @param value Source scalar.
 * @return A scalar with the original integer or floating type.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Sign(Value value);

/**
 * @brief Return one for negative inputs and zero otherwise.
 * @param value Source scalar.
 * @return A scalar with the original integer or floating type.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Step(Value value);

/**
 * @brief Return one for nonzero inputs and zero otherwise.
 * @param value Source scalar.
 * @return A scalar with the original integer or floating type.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Nonzero(Value value);

/**
 * @brief Round finite values to nearest with ties away from zero.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Round(Value value);

/**
 * @brief Round finite values to nearest with ties to even.
 * @param value Source scalar.
 * @return An expression in the input precision.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Rint(Value value);

/**
 * @brief Evaluate clamped cubic Hermite interpolation.
 * @param low Lower floating edge.
 * @param high Matching upper edge distinct from low.
 * @param value Floating coordinate.
 * @return A value in the unit interval with the original precision.
 * @throws std::logic_error For invalid operand kinds or scope.
 */
[[nodiscard]] Value SmoothStep(Value low, Value high, Value value);

/**
 * @brief Test the IEEE magnitude for any NaN payload.
 * @param x Floating scalar snapshot.
 * @return Recorded graph result.
 * @throws std::logic_error For invalid operand types or recording scope.
 */
[[nodiscard]] Value IsNan(Value x);

/**
 * @brief Detect either signed infinity.
 * @param x Floating scalar snapshot.
 * @return Recorded graph result.
 * @throws std::logic_error For invalid operand types or recording scope.
 */
[[nodiscard]] Value IsInf(Value x);

/**
 * @brief Reject both infinities and NaNs.
 * @param x Floating scalar snapshot.
 * @return Recorded graph result.
 * @throws std::logic_error For invalid operand types or recording scope.
 */
[[nodiscard]] Value IsFinite(Value x);

/**
 * @brief Replace the sign bit without changing the magnitude.
 * @param x Floating scalar snapshot.
 * @param y Source of the sign bit.
 * @return Recorded graph result.
 * @throws std::logic_error For invalid operand types or recording scope.
 */
[[nodiscard]] Value CopySign(Value x, Value y);

/**
 * @brief Compute the real cube root in the operand precision, preserving signed zero.
 * @param x Floating scalar snapshot.
 * @return Recorded graph result.
 * @throws std::logic_error For invalid operand types or recording scope.
 */
[[nodiscard]] Value Cbrt(Value x);

/**
 * @brief Compute the error function.
 * @param x Source scalar.
 * @return Scalar graph result.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Erf(Value x);

/**
 * @brief Compute the complementary error function.
 * @param x Source scalar.
 * @return Scalar graph result.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Erfc(Value x);

/**
 * @brief Compute the inverse error function.
 * @param x Source scalar.
 * @return Scalar graph result.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value ErfInv(Value x);

/**
 * @brief Compute the inverse complementary error function.
 * @param x Source scalar.
 * @return Scalar graph result.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value ErfcInv(Value x);

}  // namespace XOS::Parallix

#endif
