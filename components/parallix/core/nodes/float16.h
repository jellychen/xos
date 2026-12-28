/**
 * @file float16.h
 * @brief Build binary16 and bfloat16 expressions and access their bit patterns.
 */

#ifndef PARALLIX_CORE_NODES_FLOAT16_H
#define PARALLIX_CORE_NODES_FLOAT16_H

#include "index.h"

namespace XOS::Parallix {

/**
 * @brief Round a binary32 expression to binary16.
 * @param value Binary32 snapshot.
 * @return Typed binary16 expression.
 * @throws std::logic_error For a non-binary32 or stale operand.
 */
[[nodiscard]] Value Float16(Value value);

/**
 * @brief Round a binary32 expression to bfloat16.
 * @param value Binary32 snapshot.
 * @return Typed bfloat16 expression.
 * @throws std::logic_error For a non-binary32 or stale operand.
 */
[[nodiscard]] Value BFloat16(Value value);

/**
 * @brief Record a binary16 literal.
 * @param value Binary32 literal.
 * @return Rounded binary16 expression.
 * @throws std::logic_error Outside a recording.
 */
[[nodiscard]] Value Float16(float value);

/**
 * @brief Record a bfloat16 literal.
 * @param value Binary32 literal.
 * @return Rounded bfloat16 expression.
 * @throws std::logic_error Outside a recording.
 */
[[nodiscard]] Value BFloat16(float value);

/**
 * @brief Interpret the low sixteen bits as binary16 without rounding.
 * @param bits Unsigned word.
 * @return Typed binary16 expression with the original payload.
 * @throws std::logic_error For a non-u32 or stale operand.
 */
[[nodiscard]] Value AsFloat16(Value bits);

/**
 * @brief Interpret the low sixteen bits as bfloat16 without rounding.
 * @param bits Unsigned word.
 * @return Typed bfloat16 expression with the original payload.
 * @throws std::logic_error For a non-u32 or stale operand.
 */
[[nodiscard]] Value AsBFloat16(Value bits);

/**
 * @brief Extract a binary16 or bfloat16 encoding without numerical conversion.
 * @param value Typed floating snapshot.
 * @return Zero-extended unsigned word.
 * @throws std::logic_error For a mismatched or expired operand.
 */
[[nodiscard]] Value Bits16(Value value);

}  // namespace XOS::Parallix

#endif
