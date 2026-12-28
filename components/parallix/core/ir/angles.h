/**
 * @file angles.h
 * @brief Lower circular functions to portable, quadrant-reduced expressions.
 */

#ifndef PARALLIX_CORE_IR_ANGLES_H
#define PARALLIX_CORE_IR_ANGLES_H

#include "value.h"

#include <array>

namespace XOS::Parallix::Detail {

/**
 * @brief Evaluate sine, cosine and tangent from a common quadrant reduction.
 * @param x Angle in radians, including subnormals and signed zeros.
 * @param paired Use the joint rotation approximation when no tangent is requested.
 * @return Sine and cosine, then tangent for ordinary scalar calls or zero for a pair.
 * @throws std::logic_error For an invalid recording or operand type.
 */
[[nodiscard]] std::array<Value, 3> Periodic(Value x, bool paired);

/**
 * @brief Evaluate the inverse tangent of one argument or a coordinate pair.
 * @param y Ordinate.
 * @param x Abscissa, one in the unary case.
 * @param unary Apply the unary inverse tangent range limit.
 * @return Signed angle, including both sides of the branch cut.
 * @throws std::logic_error For an invalid recording or operand type.
 */
[[nodiscard]] Value PolarAngle(Value y, Value x, bool unary);

/**
 * @brief Evaluate an inverse sine or cosine from a clamped argument.
 * @param x Binary32 input in [-1,1].
 * @param cosine Select acos rather than asin.
 * @return Principal angle in radians.
 * @throws std::logic_error For an invalid recording or operand type.
 */
[[nodiscard]] Value Arc(Value x, bool cosine);

}  // namespace XOS::Parallix::Detail

#endif
