/**
 * @file float16-access.h
 * @brief Lower typed narrow expressions during graph recording.
 */

#ifndef PARALLIX_CORE_NODES_FLOAT16_ACCESS_H
#define PARALLIX_CORE_NODES_FLOAT16_ACCESS_H

#include "float16.h"
#include "../ir/node.h"

#include <initializer_list>

namespace XOS::Parallix::Detail {

/**
 * @brief Decode a half payload for a numeric conversion or a texture read.
 * @param bits Zero-extended half encoding.
 * @param quiet Quiet signaling NaNs on numeric conversion.
 * @return Exact binary32 expression with the original sign.
 * @throws std::logic_error For an invalid word or scope.
 */
[[nodiscard]] Value ExpandHalf(Value bits, bool quiet);

/**
 * @brief Detect either narrow floating format during graph construction.
 * @param value Candidate handle.
 * @return True for a binary16 or bfloat16 snapshot or local.
 * @throws std::logic_error Outside a recording.
 */
[[nodiscard]] bool IsFloat16(Value value);

/**
 * @brief Restrict shaped low-precision algebra to binary16.
 * @param value Candidate narrow snapshot.
 * @return True for the five-bit exponent format.
 * @throws std::logic_error For an expired handle or local.
 */
[[nodiscard]] bool IsBinary16(Value value);

/**
 * @brief Round a binary32 result to the format of a narrow operand.
 * @param model Binary16 or bfloat16 snapshot.
 * @param result Binary32 expression.
 * @return Newly rounded typed snapshot.
 * @throws std::logic_error For incompatible operands or scope.
 */
[[nodiscard]] Value NarrowLike(Value model, Value result);

/**
 * @brief Construct a scalar constant with the same precision as the operand.
 * @param model Scalar or aggregate scalar coefficient.
 * @param literal Binary32 constant.
 * @return Rounded literal or the original binary32 constant.
 * @throws std::logic_error For invalid recording scope.
 */
[[nodiscard]] Value FloatLike(Value model, float literal);

/**
 * @brief Require two snapshots with identical narrow floating formats.
 * @param a First floating expression.
 * @param b Second floating expression.
 * @throws std::logic_error For mismatched precision or scope.
 */
void CheckFloat16(Value a, Value b);

/**
 * @brief Create a fresh packed component for a consecutive derivative group.
 * @param value Binary16 component with an earlier storage instruction.
 * @param mask Shared word retaining the low sixteen bits.
 * @return Binary16 handle whose storage follows the previous component immediately.
 * @throws std::logic_error For an incompatible component or scope.
 */
[[nodiscard]] Value CopyHalf(Value value, Value mask);

/**
 * @brief Expand a narrow floating operation at the original rounding boundary.
 * @param op Primitive graph operation.
 * @param args Arguments in graph order.
 * @return A typed result, native predicate, widened scalar or empty assignment result.
 * @throws std::logic_error For incompatible or unsupported operands.
 */
[[nodiscard]] Value Float16Op(Op op, std::initializer_list<Value> args);

}  // namespace XOS::Parallix::Detail

#endif
