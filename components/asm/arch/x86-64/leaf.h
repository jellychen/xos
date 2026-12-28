/**
 * @file leaf.h
 * @brief Uses volatile AMD64 registers for stack-free integer expressions.
 */

#ifndef XOS_ASM_ARCH_X86_64_LEAF_H
#define XOS_ASM_ARCH_X86_64_LEAF_H

#include "function.h"
#include "arithmetic.h"
#include "scalar.h"

namespace XOS::ASM::Detail {

/**
 * @brief Fits a complete arithmetic expression into volatile registers.
 * @param out Empty stream that can be discarded on failure.
 * @param program Validated instructions.
 * @param targets Resolved branch destinations, null for straight-line code.
 * @return True when the generated entry is complete.
 */
inline bool
Leaf(Buffer& out, std::span<const Instruction> program, const std::size_t* targets) noexcept {
    /*
     * Keep RAX available when a destination aliases the right operand.
     */
    constexpr auto& kRegs = Sse2::kGpr;
    LeafRegisters   registers;
    std::size_t     offsets[LeafRegisters::limit_], patches[LeafRegisters::limit_]{};
    std::uint8_t    condition = 0;
    out.Bytes({0xf3, 0x0f, 0x1e, 0xfa});
    const auto initialize = [&](unsigned color, bool vector) {
        if (vector) {
            Sse2::Op(out, 0xef, color, color);
            return;
        }
        Pair(out, 0x31, kRegs[color], kRegs[color], false);
    };
    if (!registers.Assign(
            program,
            targets,
            (Bit(std::size(kRegs)) - 1) & ~Word{15},
            Sse2::kVectorMask,
            initialize,
            Bit(std::size(kRegs) - 1) | Bit(std::size(kRegs) - 2))) {
        return false;
    }
    for (std::size_t i = 0; i < program.size(); ++i) {
        offsets[i]      = out.size_;
        const auto& ins = program[i];
        if (ins.opcode_ >= Opcode::V_COPY) {
            if (!Sse2::Emit(out, ins, registers)) {
                return false;
            }
            continue;
        }
        unsigned a = kRegs[registers.reg_[ins.left_]], b = kRegs[registers.reg_[ins.right_]];
        if (registers.vector_bases_ && LeafRegisters::CanExtract(ins.opcode_)) {
            a = Sse2::WordSource(out, registers, ins.left_, ins.opcode_ == Opcode::RETURN ? 0 : 10);
            if (ins.opcode_ != Opcode::RETURN && ins.opcode_ != Opcode::MOVE) {
                b = Sse2::WordSource(out, registers, ins.right_, 11);
            }
        }
        const unsigned d  = kRegs[registers.reg_[ins.destination_]];
        unsigned       op = 0;
        using enum Opcode;
        if (ins.opcode_ >= F32_ADD && ins.opcode_ <= F64_TO_F32) {
            if (!Amd64::Float(out, ins.opcode_, d, a, b)) {
                return false;
            }
            continue;
        }
        if (ins.opcode_ >= ATOMIC_LOAD8 && ins.opcode_ <= ATOMIC_CAS64) {
            Amd64::Atomic(out, ins.opcode_, d, a, b);
            continue;
        }
        if (UsesCarry(ins.opcode_)) {
            /*
             * BT imports just bit zero of the implicit carry slot.
             * The result move preserves flags until SETB consumes CF.
             */
            const unsigned carry  = kRegs[registers.reg_[63]];
            const bool     wide   = ins.opcode_ == ADC || ins.opcode_ == SBB;
            const bool     borrow = ins.opcode_ == SBB || ins.opcode_ == SBB32;
            Pair(out, 0x89, a, 0, wide);
            Sse2::Op(out, 0xba, 4, carry, 0);
            out.Bytes({0});
            Pair(out, borrow ? 0x19 : 0x11, b, 0, wide);
            Pair(out, 0x89, 0, d);
            if (ins.destination_ != 63 && (registers.after_[i] & Bit(63))) {
                Amd64::Boolean(out, carry, 2);
            }
            continue;
        }
        switch (ins.opcode_) {
        case FENCE: out.Bytes({0x0f, 0xae, 0xf0}); continue;
        case PREFETCH:
            Sse2::Op(out, 0x18, ins.value_ ? 4 - unsigned(ins.value_) : 0, a, 0, false, true);
            continue;
        case LABEL:
        case NOP:   continue;
        case JUMP:
        case JUMP_ZERO:
        case JUMP_NONZERO:
            if (ins.opcode_ == JUMP) {
                out.Bytes({0xe9});
            } else {
                if (!condition) {
                    Pair(out, 0x85, a, a);
                    condition = ins.opcode_ == JUMP_ZERO ? 0x84 : 0x85;
                }
                out.Bytes({0x0f, condition});
                condition = 0;
            }
            patches[i] = out.size_;
            out.Put(std::uint32_t{});
            continue;
        case EQ:
        case NE:
        case ULT:
        case ULE:
        case SLT:
        case SLE:
        case EQ32:
        case NE32:
        case ULT32:
        case ULE32:
        case SLT32:
        case SLE32: {
            constexpr std::uint8_t kCodes[] = {4, 5, 2, 6, 12, 14};
            const bool             narrow   = ins.opcode_ >= EQ32;
            const auto             cc       = kCodes
                [static_cast<unsigned>(ins.opcode_) - static_cast<unsigned>(narrow ? EQ32 : EQ)];
            Pair(out, 0x39, b, a, !narrow);
            const auto& next = program[i + 1];
            if ((next.opcode_ == JUMP_ZERO || next.opcode_ == JUMP_NONZERO) &&
                next.left_ == ins.destination_ && !(registers.after_[i + 1] & Bit(next.left_))) {
                condition = 0x80 | (cc ^ (next.opcode_ == JUMP_ZERO));
            } else {
                Amd64::Boolean(out, d, cc);
            }
            continue;
        }
        case RETURN:
            Pair(out, 0x89, a, 0);
            out.Bytes({0xc3});
            continue;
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
            if (Amd64::Arithmetic(out, ins, d, a, b)) {
                continue;
            }
            const auto kind = ins.opcode_;
            const bool store =
                kind == STORE8 || kind == STORE16 || kind == STORE32 || kind == STORE64;
            if (!Memory(out, ins, a, store ? b : d)) {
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
            const bool     wide = ins.opcode_ < ADD32;
            const unsigned dest = d == b && d != a ? 0 : d;
            Pair(out, 0x89, a, dest);
            if (op == 0xaf) {
                Pair(out, op, dest, b, wide);
            } else {
                Pair(out, op, b, dest, wide);
            }
            Pair(out, 0x89, dest, d);

            /*
             * ADD/SUB and logical instructions set ZF for the entire result.
             * MOV preserves it. IMUL leaves ZF undefined.
             */
            const auto& next = program[i + 1];
            if (op != 0xaf && next.left_ == ins.destination_ &&
                (next.opcode_ == JUMP_NONZERO || next.opcode_ == JUMP_ZERO)) {
                condition = next.opcode_ == JUMP_ZERO ? 0x84 : 0x85;
            }
        }
    }
    if (!out.valid_ || !out.data_ || out.size_ > out.capacity_) {
        return false;
    }
    for (std::size_t i = 0; i < program.size(); ++i) {
        if (patches[i]) {
            const auto delta = static_cast<std::uint32_t>(offsets[targets[i]] - patches[i] - 4);
            std::memcpy(out.data_ + patches[i], &delta, sizeof(delta));
        }
    }
    return true;
}

}

#endif
