/**
 * @file elementary.h
 * @brief Lower portable logarithms and exponential weights.
 */

#ifndef PARALLIX_CORE_IR_ELEMENTARY_H
#define PARALLIX_CORE_IR_ELEMENTARY_H

#include "node.h"
#include "value.h"

#include <array>

namespace XOS::Parallix::Detail {

/**
 * @brief Evaluate a natural, binary or decimal logarithm with one final binary32 rounding.
 * @param x Binary32 input, including signed zeros and subnormals.
 * @param op Logarithm base encoded by LOG, LOG2 or LOG10.
 * @return Logarithm with a negative infinity at zero and quiet NaN for negative input.
 * @throws std::logic_error For an invalid recording or operand type.
 */
[[nodiscard]] Value Logarithm(Value x, Op op);

/**
 * @brief Reconstruct a binary32 exponential from a reduced polynomial and an integer exponent.
 * @param x Exponent of e, in natural units.
 * @return Rounded exponential, including underflow and overflow.
 * @throws std::logic_error For an invalid recording or operand type.
 */
[[nodiscard]] Value Exponential(Value x);

/**
 * @brief Evaluate three hyperbolic functions from one reduced exponential.
 * @param x Binary32 argument.
 * @return Hyperbolic sine, cosine and tangent, preserving tiny inputs for odd functions.
 * @throws std::logic_error For an invalid recording or operand type.
 */
[[nodiscard]] std::array<Value, 3> Hyperbolic(Value x);

/**
 * @brief Evaluate real binary32 powers without a target-specific pow intrinsic.
 * @param base Base of the power, including signed zero.
 * @param exponent Real exponent.
 * @return Power with odd integer signs and explicit exceptional results.
 * @throws std::logic_error For an invalid recording or operand type.
 */
[[nodiscard]] Value Power(Value base, Value exponent);

}  // namespace XOS::Parallix::Detail

#endif
