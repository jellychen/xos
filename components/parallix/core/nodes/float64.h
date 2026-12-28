/**
 * @file float64.h
 * @brief Record portable double-precision scalars and access their raw storage.
 */

#ifndef PARALLIX_CORE_NODES_FLOAT64_H
#define PARALLIX_CORE_NODES_FLOAT64_H

#include "index.h"

#include <array>

namespace XOS::Parallix {

/**
 * @brief Interpret a low and high u32 word as a binary64 scalar.
 * @param low Low 32 bits, independent of host byte order.
 * @param high Upper 32 bits containing sign and exponent.
 * @return Scoped binary64 snapshot preserving all payload bits.
 * @throws std::logic_error For non-word inputs or invalid scope.
 */
[[nodiscard]] Value AsFloat64(Value low, Value high);

/**
 * @brief Read a binary64 snapshot without a numerical conversion.
 * @param value Typed binary64 node.
 * @return Ordered low and high u32 words.
 * @throws std::logic_error For an invalid snapshot.
 */
[[nodiscard]] std::array<Value, 2> Bits64(Value value);

/**
 * @brief Record a double-precision literal without an intermediate float.
 * @param value Binary64 value.
 * @return Typed binary64 node.
 * @throws std::logic_error Outside a recording.
 */
[[nodiscard]] Value Float64(double value);

/**
 * @brief Widen a floating expression or round a fixed-width integer to double.
 * @param value Scalar expression.
 * @return Typed binary64 snapshot.
 * @throws std::logic_error For an invalid source or scope.
 */
[[nodiscard]] Value Float64(Value value);

/**
 * @brief Read a binary64 element from a low-word-first table or atomic word binding.
 * @param data Table or atomic buffer with packed pairs.
 * @param index Unsigned element offset.
 * @return Typed value or positive zero outside the complete pairs.
 * @throws std::logic_error For invalid bindings, index types or scope.
 */
[[nodiscard]] Value LoadFloat64(Value data, Value index);

/**
 * @brief Write one binary64 pair to disjoint storage, ignoring out-of-range indices.
 * @param data Atomic word buffer. The two writes are not one atomic transaction.
 * @param index Unsigned element offset owned by the current lane.
 * @param value Binary64 snapshot.
 * @throws std::logic_error For invalid storage, index, value or scope.
 */
void StoreFloat64(Value data, Value index, Value value);

}  // namespace XOS::Parallix

#endif
