/**
 * @file leaf.h
 * @brief Uses volatile AMD64 registers for stack-free integer expressions.
 */

#ifndef XOS_ASM_ARCH_X86_64_LEAF_H
#define XOS_ASM_ARCH_X86_64_LEAF_H

#include "function.h"

namespace XOS::ASM::Detail {

/**
 * @brief Emits a two-register instruction with the required REX bits.
 * @param out Native stream.
 * @param op Instruction byte, including the escaped IMUL opcode.
 * @param reg ModRM register field.
 * @param rm ModRM register operand.
 * @param wide Set REX.W for full-word operations.
 */
inline void Pair(Buffer& out, unsigned op, unsigned reg, unsigned rm, bool wide = true) noexcept {
    if (op == 0x89 && reg == rm) {
        return;
    }
    out.Put(static_cast<std::uint8_t>((wide ? 0x48 : 0x40) | ((reg >> 3) << 2) | (rm >> 3)));
    if (op == 0xaf) {
        out.Bytes({0x0f});
    }
    out.Bytes(
        {static_cast<std::uint8_t>(op),
         static_cast<std::uint8_t>(0xc0 | ((reg & 7) << 3) | (rm & 7))});
}

/**
 * @brief Emits an AMD64 scalar access through one volatile base register.
 * @param out Native stream.
 * @param ins Operation and byte displacement.
 * @param base Physical base register.
 * @param data Physical source of a store or destination of a load.
 * @return False if a general address calculation or a different operation is required.
 */
inline bool Memory(Buffer& out, const Instruction& ins, unsigned base, unsigned data) noexcept {
    using enum Opcode;
    /*
     * The leaf register set excludes RSP, RBP, R12 and R13. Reject them explicitly
     * before emitting ModRM without a SIB byte or a mandatory displacement.
     */
    if ((base & 7) == 4 || (base & 7) == 5 || ins.value_ > 0x7fffffff) {
        return false;
    }
    std::uint8_t opcode = 0;
    bool         wide   = false;
    bool         escape = false;
    switch (ins.opcode_) {
    case LOAD8:
        opcode = 0xb6;
        escape = true;
        break;
    case LOAD16:
        opcode = 0xb7;
        escape = true;
        break;
    case LOAD_S8:
        opcode = 0xbe;
        wide = escape = true;
        break;
    case LOAD_S16:
        opcode = 0xbf;
        wide = escape = true;
        break;
    case LOAD_S32:
        opcode = 0x63;
        wide   = true;
        break;
    case LOAD32: opcode = 0x8b; break;
    case LOAD64:
        opcode = 0x8b;
        wide   = true;
        break;
    case STORE8: opcode = 0x88; break;
    case STORE16:
        out.Bytes({0x66});
        opcode = 0x89;
        break;
    case STORE32: opcode = 0x89; break;
    case STORE64:
        opcode = 0x89;
        wide   = true;
        break;
    default: return false;
    }

    /*
     * Always include REX so a byte store from RDI or RSI uses DIL or SIL.
     */
    out.Put(static_cast<std::uint8_t>((wide ? 0x48 : 0x40) | ((data >> 3) << 2) | (base >> 3)));
    if (escape) {
        out.Bytes({0x0f});
    }
    out.Put(opcode);
    const unsigned mode = !ins.value_ ? 0 : ins.value_ <= 127 ? 0x40 : 0x80;
    out.Put(static_cast<std::uint8_t>(mode | ((data & 7) << 3) | (base & 7)));
    if (mode == 0x40) {
        out.Put(static_cast<std::uint8_t>(ins.value_));
    } else if (mode) {
        out.Put(static_cast<std::uint32_t>(ins.value_));
    }
    return true;
}

/**
 * @brief Fits a complete arithmetic expression into volatile registers.
 * @param out Empty stream that can be discarded on failure.
 * @param program Validated instructions.
 * @param extended Allow narrow arithmetic and additional scalar memory forms.
 * @return True when the generated entry is complete.
 */
inline bool
Leaf(Buffer& out, std::span<const Instruction> program, bool extended = false) noexcept {
    /*
     * Keep RAX available when a destination aliases the right operand.
     */
#if defined(_WIN32) || defined(__CYGWIN__)
    constexpr unsigned kRegs[] = {1, 2, 8, 9, 10, 11};
#else
    constexpr unsigned kRegs[] = {7, 6, 2, 1, 8, 9, 10, 11};
#endif
    unsigned defined = 15;
    out.Bytes({0xf3, 0x0f, 0x1e, 0xfa});
    for (const auto& ins : program) {
        if (ins.left_ >= std::size(kRegs) || ins.right_ >= std::size(kRegs) ||
            ins.destination_ >= std::size(kRegs) || !(defined & (1u << ins.left_)) ||
            !(defined & (1u << ins.right_))) {
            return false;
        }
        const unsigned a  = kRegs[ins.left_];
        const unsigned b  = kRegs[ins.right_];
        const unsigned d  = kRegs[ins.destination_];
        unsigned       op = 0;
        using enum Opcode;
        switch (ins.opcode_) {
        case NOP: continue;
        case RETURN:
            Pair(out, 0x89, a, 0);
            out.Bytes({0xc3});
            return true;
        case CONSTANT: Literal(out, d, ins.value_); break;
        case MOVE:     Pair(out, 0x89, a, d); break;
        case ADD32:
        case ADD:      op = 1; break;
        case SUB32:
        case SUB:      op = 0x29; break;
        case MUL32:
        case MUL:      op = 0xaf; break;
        case AND32:
        case AND:      op = 0x21; break;
        case OR32:
        case OR:       op = 9; break;
        case XOR32:
        case XOR:      op = 0x31; break;
        default:       {
            const auto kind = ins.opcode_;
            const bool store =
                kind == STORE8 || kind == STORE16 || kind == STORE32 || kind == STORE64;
            if (!extended || !Memory(out, ins, a, store ? b : d)) {
                return false;
            }
            if (store) {
                continue;
            }
            break;
        }
        }
        if (op) {
            /*
             * Preserve the right operand for a noncommutative update such as b = a - b.
             */
            const bool wide = ins.opcode_ < ADD32;
            if (!wide && !extended) {
                return false;
            }
            const unsigned dest = d == b && d != a ? 0 : d;
            Pair(out, 0x89, a, dest);
            if (op == 0xaf) {
                Pair(out, op, dest, b, wide);
            } else {
                Pair(out, op, b, dest, wide);
            }
            Pair(out, 0x89, dest, d);
        }
        defined |= 1u << ins.destination_;
    }
    return false;
}

}

#endif
