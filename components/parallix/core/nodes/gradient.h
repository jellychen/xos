/**
 * @file gradient.h
 * @brief Record scalar and shaped reverse-mode derivatives as ordinary portable nodes.
 */

#ifndef PARALLIX_CORE_NODES_GRADIENT_H
#define PARALLIX_CORE_NODES_GRADIENT_H

#include "math.h"

#include <span>
#include <vector>

namespace XOS::Parallix {

/**
 * @brief Differentiate a scalar result in one reverse pass.
 * @param output Scalar numeric result of a pure expression.
 * @param input Scalar, vector or matrix target in this graph.
 * @return A matching derivative, zero for integer array inputs.
 * @throws std::logic_error For invalid scope, shapes, types or unsupported effects.
 */
[[nodiscard]] Value Grad(Value output, Value input);

/**
 * @brief Compute a vector-Jacobian product in one reverse pass.
 * @param output Scalar, vector or matrix of numeric expressions.
 * @param input Scalar, vector or matrix target in this graph.
 * @param seed A cotangent matching output shape and precision.
 * @return A matching derivative, zero for integer array inputs.
 * @throws std::logic_error For invalid scope, shapes, types or unsupported effects.
 */
[[nodiscard]] Value Grad(Value output, Value input, Value seed);

/**
 * @brief Differentiate a scalar result in one reverse pass.
 * @param output Scalar numeric result of a pure expression.
 * @param inputs Borrowed scalar, vector or matrix targets in result order.
 * @return Ordered derivatives preserving input shapes, zero for integer array inputs.
 * @throws std::logic_error For invalid scope, shapes, types or unsupported effects.
 */
[[nodiscard]] std::vector<Value> Gradients(Value output, std::span<const Value> inputs);

/**
 * @brief Compute a vector-Jacobian product in one reverse pass.
 * @param output Scalar, vector or matrix of numeric expressions.
 * @param inputs Borrowed scalar, vector or matrix targets in result order.
 * @param seed A matching cotangent. Floating outputs permit an empty target list.
 * @return Ordered derivatives preserving input shapes, zero for integer array inputs.
 * @throws std::logic_error For invalid scope, shapes, types or unsupported effects.
 */
[[nodiscard]] std::vector<Value> Gradients(Value output, std::span<const Value> inputs, Value seed);

}  // namespace XOS::Parallix

#endif
