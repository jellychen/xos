/**
 * @file float64-access.h
 * @brief Share binary64 operations with the scalar and gradient recorders.
 */

#ifndef PARALLIX_CORE_NODES_FLOAT64_ACCESS_H
#define PARALLIX_CORE_NODES_FLOAT64_ACCESS_H

#include "float64.h"
#include "../ir/node.h"

#include <initializer_list>

namespace XOS::Parallix::Detail {

/**
 * @brief Record cosine and sine with a common argument reduction for rotation nodes.
 * @param angle Input angle in radians.
 * @return Cosine and sine in the input precision.
 * @throws std::logic_error For an unsupported precision or invalid recording.
 */
[[nodiscard]] std::array<Value, 2> AnglePair(Value angle);

/**
 * @brief Identify a binary64 object before type-specific expansion.
 * @param value Candidate handle.
 * @return True for a pair of binary64 words or locals.
 * @throws std::logic_error Outside a recording.
 */
[[nodiscard]] bool IsFloat64(Value value);

/**
 * @brief Attach a new identity to an immutable pair for grouped reverse-mode rules.
 * @param value Original double snapshot.
 * @param zero Shared unsigned zero, allocated before the consecutive run.
 * @return Snapshot whose high word is the next instruction.
 * @throws std::logic_error For an invalid operand or scope.
 */
[[nodiscard]] Value CopyDouble(Value value, Value zero);

/**
 * @brief Round a double to nearest integer with a chosen tie rule.
 * @param value Typed binary64 operand.
 * @param even Round ties to even instead of away from zero.
 * @return Integral-valued binary64 snapshot.
 * @throws std::logic_error For an invalid operand.
 */
[[nodiscard]] Value Round64(Value value, bool even);

/**
 * @brief Copy a binary64 sign bit with a derivative only for the magnitude source.
 * @param x Magnitude operand.
 * @param y Sign operand.
 * @return Typed binary64 result.
 * @throws std::logic_error For an invalid operand.
 */
[[nodiscard]] Value CopySign64(Value x, Value y);

/**
 * @brief Interpolate using the Warp CPU order for NaN propagation and the analytic partials.
 * @param a First endpoint.
 * @param b Second endpoint.
 * @param t Weight of the second endpoint.
 * @return Interpolated binary64 value.
 * @throws std::logic_error For invalid operand types or scope.
 */
[[nodiscard]] Value Lerp64(Value a, Value b, Value t);

/**
 * @brief Dispatch typed double operations to a portable pair of word expressions.
 * @param op Primitive graph operation.
 * @param args Original arguments in graph order.
 * @return A double, comparison, binary32 cast, local or empty assignment.
 * @throws std::logic_error For incompatible or unsupported operands.
 */
[[nodiscard]] Value Float64Op(Op op, std::initializer_list<Value> args);

}  // namespace XOS::Parallix::Detail

#endif
