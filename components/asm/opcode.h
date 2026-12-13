/**
 * @file opcode.h
 * @brief Defines the portable function instruction set.
 */

#ifndef XOS_ASM_OPCODE_H
#define XOS_ASM_OPCODE_H

#include <cstdint>

namespace XOS::ASM {

/**
 * @brief Operations accepted by the function compiler and reference evaluator.
 * @details Integer suffixes name their width in bits. Unsuffixed integers are 64 bits.
 */
enum class Opcode : std::uint16_t {
    /**
     * @brief Perform no operation.
     */
    NOP,
    /**
     * @brief Bind the integer identifier in value.
     */
    LABEL,
    /**
     * @brief Jump to the label named by value.
     */
    JUMP,
    /**
     * @brief Jump if the left operand is zero.
     */
    JUMP_ZERO,
    /**
     * @brief Jump if the left operand is nonzero.
     */
    JUMP_NONZERO,
    /**
     * @brief Return the left operand.
     */
    RETURN,
    /**
     * @brief Transfer control to the function in the right operand using four consecutive arguments
     * starting at left.
     */
    TAIL_CALL,
    /**
     * @brief Load the immediate bit pattern.
     */
    CONSTANT,
    /**
     * @brief Copy the left operand.
     */
    MOVE,
    /**
     * @brief Choose left or right according to the previous destination value.
     */
    SELECT,
    /**
     * @brief Take the address of the local byte at offset value.
     */
    LOCAL,
    /**
     * @brief Call the function in right with four words starting at left.
     */
    CALL,
    /**
     * @brief Add with wraparound at 64 bits.
     */
    ADD,
    /**
     * @brief Subtract with wraparound at 64 bits.
     */
    SUB,
    /**
     * @brief Multiply with wraparound at 64 bits.
     */
    MUL,
    /**
     * @brief Divide unsigned, producing zero for a zero divisor at 64 bits.
     */
    UDIV,
    /**
     * @brief Unsigned remainder, returning the dividend for a zero divisor at 64 bits.
     */
    UREM,
    /**
     * @brief Divide signed with defined overflow and zero divisor behavior at 64 bits.
     */
    SDIV,
    /**
     * @brief Signed remainder with defined overflow and zero divisor behavior at 64 bits.
     */
    SREM,
    /**
     * @brief Negate modulo the word size at 64 bits.
     */
    NEG,
    /**
     * @brief Bitwise intersection at 64 bits.
     */
    AND,
    /**
     * @brief Bitwise union at 64 bits.
     */
    OR,
    /**
     * @brief Bitwise exclusive or at 64 bits.
     */
    XOR,
    /**
     * @brief Complement every bit at 64 bits.
     */
    NOT,
    /**
     * @brief Shift left by a masked count at 64 bits.
     */
    SHL,
    /**
     * @brief Logical right shift by a masked count at 64 bits.
     */
    LSHR,
    /**
     * @brief Arithmetic right shift by a masked count at 64 bits.
     */
    ASHR,
    /**
     * @brief Rotate left at 64 bits.
     */
    ROTL,
    /**
     * @brief Rotate right at 64 bits.
     */
    ROTR,
    /**
     * @brief Count leading zero bits at 64 bits.
     */
    CLZ,
    /**
     * @brief Count trailing zero bits at 64 bits.
     */
    CTZ,
    /**
     * @brief Count set bits at 64 bits.
     */
    POPCOUNT,
    /**
     * @brief Reverse byte order at 64 bits.
     */
    REVERSE,
    /**
     * @brief Compare for equality at 64 bits.
     */
    EQ,
    /**
     * @brief Compare for inequality at 64 bits.
     */
    NE,
    /**
     * @brief Compare unsigned less than at 64 bits.
     */
    ULT,
    /**
     * @brief Compare unsigned less than or equal at 64 bits.
     */
    ULE,
    /**
     * @brief Compare signed less than at 64 bits.
     */
    SLT,
    /**
     * @brief Compare signed less than or equal at 64 bits.
     */
    SLE,
    /**
     * @brief Signed minimum at 64 bits.
     */
    MIN,
    /**
     * @brief Signed maximum at 64 bits.
     */
    MAX,
    /**
     * @brief Add with carry input and output in register 63 at 64 bits.
     */
    ADC,
    /**
     * @brief Subtract with borrow input and output in register 63 at 64 bits.
     */
    SBB,
    /**
     * @brief Shift the left and right pair left by the immediate count at 64 bits.
     */
    FUNNEL_LEFT,
    /**
     * @brief Shift the right and left pair right by the immediate count at 64 bits.
     */
    FUNNEL_RIGHT,
    /**
     * @brief Add with wraparound at 32 bits.
     */
    ADD32,
    /**
     * @brief Subtract with wraparound at 32 bits.
     */
    SUB32,
    /**
     * @brief Multiply with wraparound at 32 bits.
     */
    MUL32,
    /**
     * @brief Divide unsigned, producing zero for a zero divisor at 32 bits.
     */
    UDIV32,
    /**
     * @brief Unsigned remainder, returning the dividend for a zero divisor at 32 bits.
     */
    UREM32,
    /**
     * @brief Divide signed with defined overflow and zero divisor behavior at 32 bits.
     */
    SDIV32,
    /**
     * @brief Signed remainder with defined overflow and zero divisor behavior at 32 bits.
     */
    SREM32,
    /**
     * @brief Negate modulo the word size at 32 bits.
     */
    NEG32,
    /**
     * @brief Bitwise intersection at 32 bits.
     */
    AND32,
    /**
     * @brief Bitwise union at 32 bits.
     */
    OR32,
    /**
     * @brief Bitwise exclusive or at 32 bits.
     */
    XOR32,
    /**
     * @brief Complement every bit at 32 bits.
     */
    NOT32,
    /**
     * @brief Shift left by a masked count at 32 bits.
     */
    SHL32,
    /**
     * @brief Logical right shift by a masked count at 32 bits.
     */
    LSHR32,
    /**
     * @brief Arithmetic right shift by a masked count at 32 bits.
     */
    ASHR32,
    /**
     * @brief Rotate left at 32 bits.
     */
    ROTL32,
    /**
     * @brief Rotate right at 32 bits.
     */
    ROTR32,
    /**
     * @brief Count leading zero bits at 32 bits.
     */
    CLZ32,
    /**
     * @brief Count trailing zero bits at 32 bits.
     */
    CTZ32,
    /**
     * @brief Count set bits at 32 bits.
     */
    POPCOUNT32,
    /**
     * @brief Reverse byte order at 32 bits.
     */
    REVERSE32,
    /**
     * @brief Compare for equality at 32 bits.
     */
    EQ32,
    /**
     * @brief Compare for inequality at 32 bits.
     */
    NE32,
    /**
     * @brief Compare unsigned less than at 32 bits.
     */
    ULT32,
    /**
     * @brief Compare unsigned less than or equal at 32 bits.
     */
    ULE32,
    /**
     * @brief Compare signed less than at 32 bits.
     */
    SLT32,
    /**
     * @brief Compare signed less than or equal at 32 bits.
     */
    SLE32,
    /**
     * @brief Signed minimum at 32 bits.
     */
    MIN32,
    /**
     * @brief Signed maximum at 32 bits.
     */
    MAX32,
    /**
     * @brief Add with carry input and output in register 63 at 32 bits.
     */
    ADC32,
    /**
     * @brief Subtract with borrow input and output in register 63 at 32 bits.
     */
    SBB32,
    /**
     * @brief Shift the left and right pair left by the immediate count at 32 bits.
     */
    FUNNEL_LEFT32,
    /**
     * @brief Shift the right and left pair right by the immediate count at 32 bits.
     */
    FUNNEL_RIGHT32,
    /**
     * @brief Zero extend the low 8 bits.
     */
    ZEXT8,
    /**
     * @brief Sign extend the low 8 bits.
     */
    SEXT8,
    /**
     * @brief Load 8 bits at left plus byte displacement value.
     */
    LOAD8,
    /**
     * @brief Load and sign extend 8 bits at left plus value.
     */
    LOAD_S8,
    /**
     * @brief Store 8 bits from right at left plus byte displacement value.
     */
    STORE8,
    /**
     * @brief Zero extend the low 16 bits.
     */
    ZEXT16,
    /**
     * @brief Sign extend the low 16 bits.
     */
    SEXT16,
    /**
     * @brief Load 16 bits at left plus byte displacement value.
     */
    LOAD16,
    /**
     * @brief Load and sign extend 16 bits at left plus value.
     */
    LOAD_S16,
    /**
     * @brief Store 16 bits from right at left plus byte displacement value.
     */
    STORE16,
    /**
     * @brief Zero extend the low 32 bits.
     */
    ZEXT32,
    /**
     * @brief Sign extend the low 32 bits.
     */
    SEXT32,
    /**
     * @brief Load 32 bits at left plus byte displacement value.
     */
    LOAD32,
    /**
     * @brief Load and sign extend 32 bits at left plus value.
     */
    LOAD_S32,
    /**
     * @brief Store 32 bits from right at left plus byte displacement value.
     */
    STORE32,
    /**
     * @brief Load 64 bits at left plus byte displacement value.
     */
    LOAD64,
    /**
     * @brief Store 64 bits from right at left plus byte displacement value.
     */
    STORE64,
    /**
     * @brief Add in 32-bit floating point.
     */
    F32_ADD,
    /**
     * @brief Subtract in 32-bit floating point.
     */
    F32_SUB,
    /**
     * @brief Multiply in 32-bit floating point.
     */
    F32_MUL,
    /**
     * @brief Divide in 32-bit floating point.
     */
    F32_DIV,
    /**
     * @brief Negate in 32-bit floating point.
     */
    F32_NEG,
    /**
     * @brief Absolute value in 32-bit floating point.
     */
    F32_ABS,
    /**
     * @brief Square root in 32-bit floating point.
     */
    F32_SQRT,
    /**
     * @brief Minimum in 32-bit floating point.
     */
    F32_MIN,
    /**
     * @brief Maximum in 32-bit floating point.
     */
    F32_MAX,
    /**
     * @brief Copy the sign of right to left in 32-bit floating point.
     */
    F32_COPYSIGN,
    /**
     * @brief Fused multiply-add using destination as addend in 32-bit floating point.
     */
    F32_FMA,
    /**
     * @brief Convert signed integer to floating point in 32-bit floating point.
     */
    F32_FROM_S64,
    /**
     * @brief Convert unsigned integer to floating point in 32-bit floating point.
     */
    F32_FROM_U64,
    /**
     * @brief Convert signed 32-bit integer in 32-bit floating point.
     */
    F32_FROM_S32,
    /**
     * @brief Convert unsigned 32-bit integer in 32-bit floating point.
     */
    F32_FROM_U32,
    /**
     * @brief Floating comparison eq on 32-bit values.
     */
    F32_EQ,
    /**
     * @brief Floating comparison ne on 32-bit values.
     */
    F32_NE,
    /**
     * @brief Floating comparison lt on 32-bit values.
     */
    F32_LT,
    /**
     * @brief Floating comparison le on 32-bit values.
     */
    F32_LE,
    /**
     * @brief Floating comparison gt on 32-bit values.
     */
    F32_GT,
    /**
     * @brief Floating comparison ge on 32-bit values.
     */
    F32_GE,
    /**
     * @brief Floating comparison ordered on 32-bit values.
     */
    F32_ORDERED,
    /**
     * @brief Floating comparison unordered on 32-bit values.
     */
    F32_UNORDERED,
    /**
     * @brief Truncate 32-bit float to S32 with saturation.
     */
    F32_TO_S32,
    /**
     * @brief Truncate 32-bit float to U32 with saturation.
     */
    F32_TO_U32,
    /**
     * @brief Truncate 32-bit float to S64 with saturation.
     */
    F32_TO_S64,
    /**
     * @brief Truncate 32-bit float to U64 with saturation.
     */
    F32_TO_U64,
    /**
     * @brief Add in 64-bit floating point.
     */
    F64_ADD,
    /**
     * @brief Subtract in 64-bit floating point.
     */
    F64_SUB,
    /**
     * @brief Multiply in 64-bit floating point.
     */
    F64_MUL,
    /**
     * @brief Divide in 64-bit floating point.
     */
    F64_DIV,
    /**
     * @brief Negate in 64-bit floating point.
     */
    F64_NEG,
    /**
     * @brief Absolute value in 64-bit floating point.
     */
    F64_ABS,
    /**
     * @brief Square root in 64-bit floating point.
     */
    F64_SQRT,
    /**
     * @brief Minimum in 64-bit floating point.
     */
    F64_MIN,
    /**
     * @brief Maximum in 64-bit floating point.
     */
    F64_MAX,
    /**
     * @brief Copy the sign of right to left in 64-bit floating point.
     */
    F64_COPYSIGN,
    /**
     * @brief Fused multiply-add using destination as addend in 64-bit floating point.
     */
    F64_FMA,
    /**
     * @brief Convert signed integer to floating point in 64-bit floating point.
     */
    F64_FROM_S64,
    /**
     * @brief Convert unsigned integer to floating point in 64-bit floating point.
     */
    F64_FROM_U64,
    /**
     * @brief Convert signed 32-bit integer in 64-bit floating point.
     */
    F64_FROM_S32,
    /**
     * @brief Convert unsigned 32-bit integer in 64-bit floating point.
     */
    F64_FROM_U32,
    /**
     * @brief Floating comparison eq on 64-bit values.
     */
    F64_EQ,
    /**
     * @brief Floating comparison ne on 64-bit values.
     */
    F64_NE,
    /**
     * @brief Floating comparison lt on 64-bit values.
     */
    F64_LT,
    /**
     * @brief Floating comparison le on 64-bit values.
     */
    F64_LE,
    /**
     * @brief Floating comparison gt on 64-bit values.
     */
    F64_GT,
    /**
     * @brief Floating comparison ge on 64-bit values.
     */
    F64_GE,
    /**
     * @brief Floating comparison ordered on 64-bit values.
     */
    F64_ORDERED,
    /**
     * @brief Floating comparison unordered on 64-bit values.
     */
    F64_UNORDERED,
    /**
     * @brief Truncate 64-bit float to S32 with saturation.
     */
    F64_TO_S32,
    /**
     * @brief Truncate 64-bit float to U32 with saturation.
     */
    F64_TO_U32,
    /**
     * @brief Truncate 64-bit float to S64 with saturation.
     */
    F64_TO_S64,
    /**
     * @brief Truncate 64-bit float to U64 with saturation.
     */
    F64_TO_U64,
    /**
     * @brief Widen a float to double.
     */
    F32_TO_F64,
    /**
     * @brief Narrow a double to float.
     */
    F64_TO_F32,
    /**
     * @brief Upper half of an unsigned 64-bit product.
     */
    MUL_HIGH,
    /**
     * @brief Upper half of a signed 64-bit product.
     */
    SMUL_HIGH,
    /**
     * @brief Reverse the low two bytes.
     */
    SWAP16,
    /**
     * @brief Accumulate a 64-bit product in the destination.
     */
    MUL_ADD,
    /**
     * @brief Accumulate a 32-bit product in the destination.
     */
    MUL_ADD32,
    /**
     * @brief Test signed addition for overflow.
     */
    ADD_OVERFLOW,
    /**
     * @brief Test signed subtraction for overflow.
     */
    SUB_OVERFLOW,
    /**
     * @brief Test signed multiplication for overflow.
     */
    MUL_OVERFLOW,
    /**
     * @brief Test signed 32-bit addition for overflow.
     */
    ADD_OVERFLOW32,
    /**
     * @brief Test signed 32-bit subtraction for overflow.
     */
    SUB_OVERFLOW32,
    /**
     * @brief Test signed 32-bit multiplication for overflow.
     */
    MUL_OVERFLOW32,
    /**
     * @brief Hint that the address in left will be read, with locality zero through three in value.
     */
    PREFETCH,
    /**
     * @brief Sequentially consistent memory barrier.
     */
    FENCE,
    /**
     * @brief Read the pointed value atomically at 8 bits.
     */
    ATOMIC_LOAD8,
    /**
     * @brief Write right to the pointed value atomically at 8 bits.
     */
    ATOMIC_STORE8,
    /**
     * @brief Replace and return the previous value atomically at 8 bits.
     */
    ATOMIC_EXCHANGE8,
    /**
     * @brief Add right and return the previous value atomically at 8 bits.
     */
    ATOMIC_ADD8,
    /**
     * @brief Compare previous destination with memory and return the observed value atomically at 8
     * bits.
     */
    ATOMIC_CAS8,
    /**
     * @brief Read the pointed value atomically at 16 bits.
     */
    ATOMIC_LOAD16,
    /**
     * @brief Write right to the pointed value atomically at 16 bits.
     */
    ATOMIC_STORE16,
    /**
     * @brief Replace and return the previous value atomically at 16 bits.
     */
    ATOMIC_EXCHANGE16,
    /**
     * @brief Add right and return the previous value atomically at 16 bits.
     */
    ATOMIC_ADD16,
    /**
     * @brief Compare previous destination with memory and return the observed value atomically at
     * 16 bits.
     */
    ATOMIC_CAS16,
    /**
     * @brief Read the pointed value atomically at 32 bits.
     */
    ATOMIC_LOAD32,
    /**
     * @brief Write right to the pointed value atomically at 32 bits.
     */
    ATOMIC_STORE32,
    /**
     * @brief Replace and return the previous value atomically at 32 bits.
     */
    ATOMIC_EXCHANGE32,
    /**
     * @brief Add right and return the previous value atomically at 32 bits.
     */
    ATOMIC_ADD32,
    /**
     * @brief Compare previous destination with memory and return the observed value atomically at
     * 32 bits.
     */
    ATOMIC_CAS32,
    /**
     * @brief Read the pointed value atomically at 64 bits.
     */
    ATOMIC_LOAD64,
    /**
     * @brief Write right to the pointed value atomically at 64 bits.
     */
    ATOMIC_STORE64,
    /**
     * @brief Replace and return the previous value atomically at 64 bits.
     */
    ATOMIC_EXCHANGE64,
    /**
     * @brief Add right and return the previous value atomically at 64 bits.
     */
    ATOMIC_ADD64,
    /**
     * @brief Compare previous destination with memory and return the observed value atomically at
     * 64 bits.
     */
    ATOMIC_CAS64,
    /**
     * @brief Copy the left vector using the vector layout in value.
     */
    V_COPY,
    /**
     * @brief Load from the address in left using the vector layout in value.
     */
    V_LOAD,
    /**
     * @brief Store right at the address in left using the vector layout in value.
     */
    V_STORE,
    /**
     * @brief Broadcast the low lane of left using the vector layout in value.
     */
    V_SPLAT,
    /**
     * @brief Read the selected lane of left using the vector layout in value.
     */
    V_EXTRACT,
    /**
     * @brief Insert the low lane of right into a copy of left using the vector layout in value.
     */
    V_INSERT,
    /**
     * @brief Permute lanes using indices from right, zeroing out-of-range lanes using the vector
     * layout in value.
     */
    V_SHUFFLE,
    /**
     * @brief Gather the high bit of each lane into a mask using the vector layout in value.
     */
    V_SIGN,
    /**
     * @brief Add lanes with wraparound using the vector layout in value.
     */
    V_ADD,
    /**
     * @brief Subtract lanes with wraparound using the vector layout in value.
     */
    V_SUB,
    /**
     * @brief Multiply lanes with wraparound using the vector layout in value.
     */
    V_MUL,
    /**
     * @brief Intersect bits using the vector layout in value.
     */
    V_AND,
    /**
     * @brief Combine bits using the vector layout in value.
     */
    V_OR,
    /**
     * @brief Toggle bits using the vector layout in value.
     */
    V_XOR,
    /**
     * @brief Zero extend low lanes to twice their original width.
     */
    V_EXTEND,
    /**
     * @brief Sign extend low lanes to twice their original width.
     */
    V_EXTEND_SIGNED,
    /**
     * @brief Extract and sign extend a lane.
     */
    V_EXTRACT_SIGNED,
    /**
     * @brief Add floating lanes using the vector layout in value.
     */
    V_FADD,
    /**
     * @brief Subtract floating lanes using the vector layout in value.
     */
    V_FSUB,
    /**
     * @brief Multiply floating lanes using the vector layout in value.
     */
    V_FMUL,
    /**
     * @brief Divide floating lanes using the vector layout in value.
     */
    V_FDIV,
};

}

#endif
