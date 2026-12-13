/**
 * @file instruction.h
 * @brief Defines register operands and immediate data for function compilation.
 */

#ifndef XOS_ASM_INSTRUCTION_H
#define XOS_ASM_INSTRUCTION_H

#include "opcode.h"

namespace XOS::ASM {

/**
 * @brief Bit container for pointers, signed and unsigned values, and floating registers.
 */
using Word = std::uint64_t;

/**
 * @brief Calling convention for native entries and user-supplied call targets.
 */
using NativeFunction = Word(Word, Word, Word, Word);

/**
 * @brief Describes a register operation. Unused fields should be zero.
 * @details Registers 0 through 3 hold incoming arguments. The remaining 60 start at zero.
 * Register 63 carries the carry or borrow bit between ADC or SBB operations.
 */
struct Instruction {
    /**
     * @brief Selected operation.
     */
    Opcode opcode_ = Opcode::NOP;

    /**
     * @brief Output register, or old value for read-modify-write instructions.
     */
    std::uint8_t destination_ = 0;

    /**
     * @brief First source, branch condition, return register, or memory address.
     */
    std::uint8_t left_ = 0;

    /**
     * @brief Second source, stored value, or native call target.
     */
    std::uint8_t right_ = 0;

    /**
     * @brief Literal, label identifier, byte displacement, or vector layout.
     */
    Word value_ = 0;
};

/**
 * @brief Packs a vector layout into the instruction immediate.
 * @param bytes Vector width in bytes, 8, 16, 32 or 64.
 * @param laneBytes Element width in bytes, either 1, 2, 4 or 8.
 * @param lane Zero-based lane for insert and extract operations.
 * @return Layout checked during compilation.
 */
[[nodiscard]] constexpr Word
VectorLayout(unsigned bytes, unsigned laneBytes, unsigned lane = 0) noexcept {
    return bytes > 64 || laneBytes > 8 || lane >= 64
               ? 0
               : bytes | (Word{laneBytes} << 8) | (Word{lane} << 16);
}

}

#endif
