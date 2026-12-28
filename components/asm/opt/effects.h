/**
 * @file effects.h
 * @brief Models explicit and implicit register dependencies for the portable optimizer.
 */

#ifndef XOS_ASM_OPT_EFFECTS_H
#define XOS_ASM_OPT_EFFECTS_H

#include "../instruction.h"

namespace XOS::ASM::Detail {

/**
 * @brief Forms a register set containing one validated register.
 * @param reg Register number from zero through 63.
 * @return Corresponding mask.
 */
[[nodiscard]] constexpr Word Bit(unsigned reg) noexcept {
    return Word{1} << reg;
}

/**
 * @brief Identifies instructions with a label operand.
 * @param op Valid opcode.
 * @return True for unconditional or conditional branches.
 */
[[nodiscard]] constexpr bool IsBranch(Opcode op) noexcept {
    using enum Opcode;
    return op == JUMP || op == JUMP_ZERO || op == JUMP_NONZERO;
}

/**
 * @brief Identifies instructions without a fallthrough edge.
 * @param op Valid opcode.
 * @return True if the next instruction is never reached by fallthrough.
 */
[[nodiscard]] constexpr bool Stops(Opcode op) noexcept {
    using enum Opcode;
    return op == RETURN || op == TAIL_CALL || op == JUMP;
}

/**
 * @brief Identifies instructions that consume and update register 63.
 * @param op Valid opcode.
 * @return True for both sizes of add with carry and subtract with borrow.
 */
[[nodiscard]] constexpr bool UsesCarry(Opcode op) noexcept {
    using enum Opcode;
    return op == ADC || op == SBB || op == ADC32 || op == SBB32;
}

/**
 * @brief Restricts folding and dead result removal to deterministic integer operations.
 * @param op Valid opcode.
 * @return True for a single pure integer result without implicit writes or external effects.
 */
[[nodiscard]] constexpr bool IsPure(Opcode op) noexcept {
    using enum Opcode;
    return op == CONSTANT || op == MOVE || op == SELECT ||
           (op >= ADD && op <= FUNNEL_RIGHT32 && !UsesCarry(op)) || op == ZEXT8 || op == SEXT8 ||
           op == ZEXT16 || op == SEXT16 || op == ZEXT32 || op == SEXT32 ||
           (op >= MUL_HIGH && op <= MUL_OVERFLOW32);
}

/**
 * @brief Nontrapping vector operations may be dropped but never folded as scalar words.
 * @param op Validated operation code.
 * @return True for a side-effect-free integer vector definition.
 */
[[nodiscard]] constexpr bool PureVector(Opcode op) noexcept {
    using enum Opcode;
    return op == V_COPY || (op >= V_SPLAT && op <= V_EXTRACT_SIGNED);
}

/**
 * @brief Recognizes definitions that may be removed when none of their output words are live.
 * @param op Validated operation code.
 * @return True when the unused definition can be discarded.
 */
[[nodiscard]] constexpr bool Discardable(Opcode op) noexcept {
    return IsPure(op) || PureVector(op);
}

/**
 * @brief The second source spans an entire vector, rather than one word.
 * @param op Validated operation code.
 * @return True when the second operand spans the full layout.
 */
[[nodiscard]] constexpr bool VectorRight(Opcode op) noexcept {
    using enum Opcode;
    return op == V_STORE || op == V_SHUFFLE || (op >= V_ADD && op <= V_XOR) || op >= V_FADD;
}

/**
 * @brief Identifies atomic operations sharing one width-independent layout.
 * @param op Atomic opcode from ATOMIC_LOAD8 through ATOMIC_CAS64.
 * @return Zero for load, one for store, two for exchange, three for add and four for CAS.
 */
[[nodiscard]] constexpr unsigned AtomicKind(Opcode op) noexcept {
    return (static_cast<unsigned>(op) - static_cast<unsigned>(Opcode::ATOMIC_LOAD8)) % 5;
}

/**
 * @brief Mask for one validated vector group, including the last word of a partial overlap.
 * @param ins Validated instruction to lower.
 * @param start First slot in the validated vector group.
 * @return Mask including every word touched by the group.
 */
[[nodiscard]] constexpr Word VectorGroup(const Instruction& ins, unsigned start) noexcept {
    return (Bit((ins.value_ & 255) / sizeof(Word)) - 1) << start;
}

/**
 * @brief Describes registers written on fallthrough.
 * @param ins Validated instruction.
 * @return Destination set, including grouped vector outputs.
 */
[[nodiscard]] constexpr Word Writes(const Instruction& ins) noexcept {
    using enum Opcode;
    const auto op = ins.opcode_;
    if (op <= TAIL_CALL || op == STORE8 || op == STORE16 || op == STORE32 || op == STORE64 ||
        op == PREFETCH || op == FENCE ||
        (op >= ATOMIC_LOAD8 && op <= ATOMIC_CAS64 && AtomicKind(op) == 1)) {
        return 0;
    }
    if (op >= V_COPY) {
        if (op == V_STORE) {
            return 0;
        }
        if (op == V_EXTRACT || op == V_EXTRACT_SIGNED || op == V_SIGN) {
            return Bit(ins.destination_);
        }
        return VectorGroup(ins, ins.destination_);
    }
    return Bit(ins.destination_) | (UsesCarry(op) ? Bit(63) : 0);
}

/**
 * @brief Collects dependencies including old destinations, carry and grouped arguments.
 * @param ins Validated instruction.
 * @return Registers needed before the operation, including both vector source groups.
 */
[[nodiscard]] constexpr Word Reads(const Instruction& ins) noexcept {
    using enum Opcode;
    const auto op = ins.opcode_;
    const Word a  = Bit(ins.left_);
    const Word b  = Bit(ins.right_);
    if (op >= V_COPY) {
        if (op == V_LOAD || op == V_SPLAT) {
            return a;
        }
        if (op == V_STORE) {
            return a | VectorGroup(ins, ins.right_);
        }
        const Word left = VectorGroup(ins, ins.left_);
        if (op == V_INSERT) {
            return left | b;
        }
        if (VectorRight(op)) {
            return left | VectorGroup(ins, ins.right_);
        }
        return left;
    }
    if (op >= ATOMIC_LOAD8) {
        const auto kind = AtomicKind(op);
        return a | (kind == 0 ? 0 : b) | (kind == 4 ? Bit(ins.destination_) : 0);
    }
    switch (op) {
    case NOP:
    case LABEL:
    case JUMP:
    case CONSTANT:
    case LOCAL:
    case FENCE:        return 0;
    case CALL:
    case TAIL_CALL:    return (Word{15} << ins.left_) | b;
    case SELECT:
    case MUL_ADD:
    case MUL_ADD32:
    case F32_FMA:
    case F64_FMA:      return a | b | Bit(ins.destination_);
    case JUMP_ZERO:
    case JUMP_NONZERO:
    case RETURN:
    case MOVE:
    case NEG:
    case NEG32:
    case NOT:
    case NOT32:
    case CLZ:
    case CLZ32:
    case CTZ:
    case CTZ32:
    case POPCOUNT:
    case POPCOUNT32:
    case REVERSE:
    case REVERSE32:
    case SWAP16:
    case ZEXT8:
    case SEXT8:
    case ZEXT16:
    case SEXT16:
    case ZEXT32:
    case SEXT32:
    case LOAD8:
    case LOAD_S8:
    case LOAD16:
    case LOAD_S16:
    case LOAD32:
    case LOAD_S32:
    case LOAD64:
    case PREFETCH:     return a;
    default:
        /*
         * An unused right operand on a unary floating operation is harmlessly kept live.
         */
        return a | b | (UsesCarry(op) ? Bit(63) : 0);
    }
}

}

#endif
