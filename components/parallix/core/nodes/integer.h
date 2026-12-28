/**
 * @file integer.h
 * @brief Build fixed-width integer nodes from raw words or literals.
 */

#ifndef PARALLIX_CORE_NODES_INTEGER_H
#define PARALLIX_CORE_NODES_INTEGER_H

#include "index.h"

#include <cstdint>

namespace XOS::Parallix {

/**
 * @brief Choose the width and signed interpretation of a graph integer.
 */
enum class IntegerType {
    /**
     * @brief Signed 8-bit scalar.
     */
    I8,

    /**
     * @brief Unsigned 8-bit scalar.
     */
    U8,

    /**
     * @brief Signed 16-bit scalar.
     */
    I16,

    /**
     * @brief Unsigned 16-bit scalar.
     */
    U16,

    /**
     * @brief Signed 32-bit scalar.
     */
    I32,

    /**
     * @brief Unsigned 32-bit scalar.
     */
    U32,

    /**
     * @brief Signed 64-bit scalar.
     */
    I64,

    /**
     * @brief Unsigned 64-bit scalar.
     */
    U64
};

/**
 * @brief Record a fixed-width scalar from a low u32 word, zero-extending to 64 bits.
 * @param type Requested width and sign.
 * @param low Raw unsigned word.
 * @return Integer snapshot with any excess bits discarded.
 * @throws std::logic_error For invalid scope, representation or word type.
 */
[[nodiscard]] Value Integer(IntegerType type, Value low);

/**
 * @brief Record a 64-bit scalar from two u32 words without host conversion.
 * @param type I64 or U64.
 * @param low Least significant word.
 * @param high Most significant word.
 * @return Integer snapshot in the current recording.
 * @throws std::logic_error For invalid scope, representation or word types.
 */
[[nodiscard]] Value Integer(IntegerType type, Value low, Value high);

/**
 * @brief Record an integer literal, retaining exactly its low width bits.
 * @param type Requested width and sign.
 * @param bits Literal bits, including negative constants converted modulo 2^64.
 * @return Typed immutable scalar.
 * @throws std::logic_error For invalid scope or representation.
 */
[[nodiscard]] Value Integer(IntegerType type, std::uint64_t bits);

/**
 * @brief Read the low bits of a snapshot without sign extension.
 * @param value Integer expression.
 * @return Native u32 node, zero-padded for 8-bit and 16-bit inputs.
 * @throws std::logic_error For a noninteger, local or inaccessible value.
 */
[[nodiscard]] Value LowWord(Value value);

/**
 * @brief Read the most significant word of a 64-bit snapshot.
 * @param value I64 or U64 expression.
 * @return Native u32 node retaining the sign bit.
 * @throws std::logic_error For an invalid snapshot or a smaller width.
 */
[[nodiscard]] Value HighWord(Value value);

/**
 * @brief Invert each bit within the operand width.
 * @param value Integer scalar, vector or matrix.
 * @return Bitwise complement with the original shape and integer type.
 * @throws std::logic_error For an invalid snapshot.
 */
[[nodiscard]] Value operator~(Value value);

/**
 * @brief Divide two integers rounding the quotient toward negative infinity.
 * @param a Dividend.
 * @param b Divisor of the same type.
 * @return Integer quotient or zero for a zero divisor.
 * @throws std::logic_error For invalid or mismatched operands.
 */
[[nodiscard]] Value FloorDiv(Value a, Value b);

}  // namespace XOS::Parallix

#endif
