/**
 * @file integer.h
 * @brief Common lowering of modular arithmetic on single and paired-word ABIs.
 */

#ifndef XOS_ASM_ARCH_INTEGER_H
#define XOS_ASM_ARCH_INTEGER_H

#include "buffer.h"

namespace XOS::ASM::Detail {

/**
 * @brief Index into each target's add, subtract, AND, OR and XOR encodings.
 * @param op Validated operation code.
 * @return Operation index from zero through four, or five for a fallback.
 */
constexpr unsigned IntegerOp(Opcode op) noexcept {
    using enum Opcode;
    switch (op) {
    case ADD:
    case ADD32: return 0;
    case SUB:
    case SUB32: return 1;
    case AND:
    case AND32: return 2;
    case OR:
    case OR32:  return 3;
    case XOR:
    case XOR32: return 4;
    default:    return 5;
    }
}

/**
 * @brief Emit low word first so carry/borrow survives into the upper word.
 * @details Slot transfers must preserve the relevant flag or reserved temporary.
 * Each half is loaded before its store, including when either input aliases the result.
 * @param ins Validated instruction to lower.
 * @param big Whether the high fragment occupies the lower address.
 * @param a Left input register.
 * @param b Right input register.
 * @param slot Callback for reading and writing frame fragments.
 * @param binary Emitter for one arithmetic fragment.
 * @param zero Emitter that clears the high fragment of a narrow result.
 * @return True after emitting both fragments, false for unsupported operations.
 */
template <typename Slot, typename Binary, typename Zero>
inline bool PairedInteger(
    const Instruction& ins,
    bool               big,
    unsigned           a,
    unsigned           b,
    Slot               slot,
    Binary             binary,
    Zero               zero) noexcept {
    const auto op = IntegerOp(ins.opcode_);
    if (op >= 5) {
        return false;
    }
    for (unsigned half = 0; half < 2; ++half) {
        const unsigned offset = (big ? 1 - half : half) * 4;
        if (half && ins.opcode_ >= Opcode::ADD32) {
            zero();
        } else {
            slot(a, 8 * ins.left_ + offset, false);
            slot(b, 8 * ins.right_ + offset, false);
            binary(op, half != 0);
        }
        slot(a, 8 * ins.destination_ + offset, true);
    }
    return true;
}

}

#endif
