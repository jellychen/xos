/**
 * @file float64-arithmetic.h
 * @brief Evaluate binary64 operations through portable unsigned word pairs.
 */

#ifndef PARALLIX_CORE_IR_FLOAT64_ARITHMETIC_H
#define PARALLIX_CORE_IR_FLOAT64_ARITHMETIC_H

#include "node.h"
#include "value.h"

namespace XOS::Parallix::Detail {

/**
 * @brief Evaluate one binary64 arithmetic instruction on unsigned word pairs.
 * @param op Add, subtract, multiply, divide or truncated remainder.
 * @param a First raw encoding.
 * @param b Second raw encoding.
 * @return Raw binary64 encoding.
 * @throws std::logic_error For an unsupported opcode or invalid values.
 */
[[nodiscard]] Value Binary64Arithmetic(Op op, Value a, Value b);

/**
 * @brief Compute a fused product and sum with one rounding after cancellation.
 * @param a First binary64 multiplicand.
 * @param b Second binary64 multiplicand.
 * @param c Binary64 addend.
 * @return Raw fused result in low-word-first representation.
 * @throws std::logic_error For invalid operands.
 */
[[nodiscard]] Value Binary64Fma(Value a, Value b, Value c);

/**
 * @brief Extract a binary64 square root one pair of input bits at a time.
 * @param bits Raw operand bits.
 * @return Correctly rounded root preserving signed zeros and NaN payloads.
 * @throws std::logic_error For invalid operands.
 */
[[nodiscard]] Value Binary64Root(Value bits);

/**
 * @brief Widen a binary32 encoding exactly, including subnormals.
 * @param bits Raw binary32 encoding.
 * @return Binary64 word pair.
 * @throws std::logic_error For invalid operands.
 */
[[nodiscard]] Value Binary64Widen(Value bits);

/**
 * @brief Round binary64 bits to binary32 without an intermediate floating-point conversion.
 * @param bits Source binary64 bits.
 * @return Raw binary32 word with ties rounded to even.
 * @throws std::logic_error For invalid operands.
 */
[[nodiscard]] Value Binary64Narrow(Value bits);

/**
 * @brief Convert an unsigned magnitude to binary64, with one final rounding.
 * @param magnitude Absolute integer value.
 * @param sign IEEE sign in bit 31 of the high word.
 * @return Encoded binary64 value.
 * @throws std::logic_error For invalid operands.
 */
[[nodiscard]] Value Binary64Integer(Value magnitude, Value sign);

}  // namespace XOS::Parallix::Detail

#endif
