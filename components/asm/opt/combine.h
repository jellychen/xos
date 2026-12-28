/**
 * @file combine.h
 * @brief Simplifies integer expressions using reaching definitions and known high zeros.
 */

#ifndef XOS_ASM_OPT_COMBINE_H
#define XOS_ASM_OPT_COMBINE_H

#include "effects.h"

#include <span>

namespace XOS::ASM::Detail {

/**
 * @brief Gives a conservative bound on the number of significant unsigned result bits.
 * @param op Single-result integer opcode.
 * @return Maximum bit width, or 64 if the high bits are not known to be zero.
 */
[[nodiscard]] constexpr unsigned UnsignedWidth(Opcode op) noexcept {
    using enum Opcode;
    if ((op >= EQ && op <= SLE) || (op >= EQ32 && op <= SLE32) ||
        (op >= ADD_OVERFLOW && op <= MUL_OVERFLOW32)) {
        return 1;
    }
    if (op == ZEXT8 || op == LOAD8 || op == CLZ || op == CTZ || op == POPCOUNT || op == CLZ32 ||
        op == CTZ32 || op == POPCOUNT32) {
        return 8;
    }
    if (op == ZEXT16 || op == LOAD16 || op == SWAP16) {
        return 16;
    }
    return (op >= ADD32 && op <= FUNNEL_RIGHT32) || op == ZEXT32 || op == LOAD32 || op == MUL_ADD32
               ? 32
               : 64;
}

/**
 * @brief Attempts to remove a redundant extension or cancel two modular operations.
 * @param prior Earlier validated instructions in execution order.
 * @param ins Pure instruction rewritten in place only on an exact match.
 * @param reverse True to match a definition on the right of the current expression.
 * @return True if the instruction was simplified.
 */
[[nodiscard]] inline bool
CombineOperand(std::span<const Instruction> prior, Instruction& ins, bool reverse) noexcept {
    using enum Opcode;

    /*
     * Stop at the nearest definition, even when that definition does not
     * match. A register name alone does not identify a value across writes.
     */
    constexpr std::size_t kWindow = 16;
    const auto            op      = ins.opcode_;
    const auto            input   = reverse ? ins.right_ : ins.left_;
    const auto            other   = reverse ? ins.left_ : ins.right_;
    Word                  changed = 0;
    for (std::size_t i = 0; i < kWindow && i < prior.size(); ++i) {
        const auto& prev = prior[prior.size() - 1 - i];
        if (prev.opcode_ == LABEL || IsBranch(prev.opcode_) || Stops(prev.opcode_)) {
            break;
        }
        const Word written = Writes(prev);
        if (!(written & Bit(input))) {
            changed |= written;
            continue;
        }
        if (prev.destination_ != input || UsesCarry(prev.opcode_)) {
            break;
        }

        /*
         * A narrowing identity may reuse the current word only if the
         * producer already cleared every bit outside the requested width.
         */
        const auto producer = prev.opcode_;
        if (!reverse && ((op == ZEXT8 || op == ZEXT16 || op == ZEXT32) &&
                         UnsignedWidth(producer) <= UnsignedWidth(op))) {
            ins = {MOVE, ins.destination_, input};
            return true;
        }
        if (!IsPure(producer) || ((changed | written) & Reads(prev))) {
            break;
        }

        /*
         * Cancellation restores the original operand. Narrow forms still
         * truncate the result even when the two operations are inverses.
         */
        const bool narrow = op >= ADD32 && op <= FUNNEL_RIGHT32;
        const auto copy   = narrow ? ZEXT32 : MOVE;
        const auto a = prev.left_, b = prev.right_, d = ins.destination_;
        if (op == producer && (op == NEG || op == NOT || op == REVERSE || op == NEG32 ||
                               op == NOT32 || op == REVERSE32)) {
            ins = {copy, d, a};
            return true;
        }
        if ((op == XOR || op == XOR32) && op == producer && (a == other || b == other)) {
            ins = {copy, d, a == other ? b : a};
            return true;
        }
        if ((op == ADD || op == ADD32) && producer == (narrow ? SUB32 : SUB) && b == other) {
            ins = {copy, d, a};
            return true;
        }
        if (op == SUB || op == SUB32) {
            if (!reverse && producer == (narrow ? ADD32 : ADD) && (a == other || b == other)) {
                ins = {copy, d, a == other ? b : a};
                return true;
            }
            if (reverse && producer == op && a == other) {
                ins = {copy, d, b};
                return true;
            }
        }
        if ((a == other || b == other) &&
            ((op == AND && producer == OR) || (op == OR && producer == AND) ||
             (op == AND32 && producer == OR32) || (op == OR32 && producer == AND32))) {
            ins = {copy, d, other};
            return true;
        }
        break;
    }
    return false;
}

/**
 * @brief Visits only operands that can participate in a supported identity.
 * @param prior Earlier instructions borrowed until the end of the lookup.
 * @param ins Validated integer definition.
 */
inline void Combine(std::span<const Instruction> prior, Instruction& ins) noexcept {
    using enum Opcode;
    switch (ins.opcode_) {
    case ADD:
    case ADD32:
    case SUB:
    case SUB32:
    case XOR:
    case XOR32:
    case AND:
    case AND32:
    case OR:
    case OR32:
        if (!CombineOperand(prior, ins, false)) {
            static_cast<void>(CombineOperand(prior, ins, true));
        }
        break;
    case ZEXT8:
    case ZEXT16:
    case ZEXT32:
    case NOT:
    case NOT32:
    case NEG:
    case NEG32:
    case REVERSE:
    case REVERSE32: static_cast<void>(CombineOperand(prior, ins, false)); break;
    default:        break;
    }
}

}

#endif
