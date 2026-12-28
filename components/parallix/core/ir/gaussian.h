/**
 * @file gaussian.h
 * @brief Lower Gaussian functions to shared f32 arithmetic.
 */

#ifndef PARALLIX_CORE_IR_GAUSSIAN_H
#define PARALLIX_CORE_IR_GAUSSIAN_H

#include "value.h"

#include <array>

namespace XOS::Parallix::Detail {

/**
 * @brief Reduce a positive normal logarithm to a symmetric series.
 * @param x Positive normal f32 value.
 * @return Natural logarithm of x.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value PositiveLog(Value x);

/**
 * @brief Evaluate erf and erfc together before rounding the small tail.
 * @param x Source scalar.
 * @return Error function followed by its complement.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] std::array<Value, 2> ErrorFunctions(Value x);

/**
 * @brief Invert the error function or its complement using central and tail series.
 * @param x Source scalar.
 * @param complement Interpret x as an erfc probability.
 * @return Inverse value, signed infinity at endpoints or NaN outside the domain.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value InverseErrorFunction(Value x, bool complement);

}  // namespace XOS::Parallix::Detail

#endif
