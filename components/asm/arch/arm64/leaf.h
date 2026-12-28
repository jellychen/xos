/**
 * @file leaf.h
 * @brief Emits stack-free AArch64 arithmetic using only caller-saved registers.
 */

#ifndef XOS_ASM_ARCH_ARM64_LEAF_H
#define XOS_ASM_ARCH_ARM64_LEAF_H

#include "arithmetic.h"
#include "atomic.h"
#include "function.h"
#include "registers.h"

namespace XOS::ASM::Detail {

/**
 * @brief Emit a bounded stack-free function, then resolve branches in private scratch.
 * @param out Discardable scratch buffer used only when emission succeeds.
 * @param program Validated instruction sequence borrowed for this call.
 * @param targets Validated and relocated instruction indices, null without labels.
 * @return True for a complete function that fits the output buffer.
 */
inline bool
Leaf(Buffer& out, std::span<const Instruction> program, const std::size_t* targets) noexcept {
    using enum Opcode;

    /*
     * One offset per possible instruction in the short function buffer. Even the
     * shortest conditional branch reaches every byte of this buffer.
     */
    std::size_t offsets[LeafRegisters::limit_];
    unsigned    flags[LeafRegisters::limit_]{};
    if (program.size() > std::size(offsets)) {
        return false;
    }
    LeafRegisters registers;
    out.Put(0xd503245fu);
    const auto initialize = [&](unsigned reg, bool vector) {
        out.Put((vector ? 0x4f000400u : 0xaa1f03e0u) | reg);
    };

    /*
     * Keep x13 through x15 free for multi-instruction arithmetic and atomics.
     * Reserve x16 and x17 when scalar reads cross the vector bank.
     */
    if (!registers.Assign(program, targets, 0x31ff0u, 0xffff0000u, initialize, Bit(16) | Bit(17))) {
        return false;
    }
    const auto word = [&](unsigned slot, unsigned scratch) {
        if (registers.vector_bases_ & Bit(slot)) {
            /*
             * fmov xD, dA
             */
            out.Put(0x9e660000u | (registers.reg_[slot] << 5) | scratch);
        } else if ((registers.vector_bases_ << 1) & Bit(slot)) {
            /*
             * mov xD, vA.d[1]
             */
            out.Put(0x4e183c00u | (registers.reg_[slot - 1] << 5) | scratch);
        } else {
            return registers.reg_[slot];
        }
        return scratch;
    };
    for (std::size_t i = 0; i < program.size(); ++i) {
        offsets[i]         = out.size_;
        const auto&    ins = program[i];
        unsigned       a   = registers.reg_[ins.left_];
        unsigned       b   = registers.reg_[ins.right_];
        const unsigned d   = registers.reg_[ins.destination_];
        const auto     op  = ins.opcode_;
        if (registers.vector_bases_ && LeafRegisters::CanExtract(op)) {
            a = word(ins.left_, op == RETURN ? 0 : 16);
            if (op != RETURN && op != MOVE && (Reads(ins) & Bit(ins.right_))) {
                b = word(ins.right_, 17);
            }
        }
        if (op >= V_COPY) {
            if (!VectorLeaf(out, ins, d, a, b)) {
                return false;
            }
            continue;
        }
        if (op >= F32_ADD && op <= F64_TO_F32) {
            if (!FloatLeaf(out, op, d, a, b)) {
                return false;
            }
            continue;
        }
        if (op >= ATOMIC_LOAD8 && op <= ATOMIC_CAS64) {
            AtomicLeaf(out, op, d, a, b);
            continue;
        }

        /*
         * Carry is a virtual register with the same lifetime rules as the
         * operands. SBC consumes the complement of the incoming borrow.
         */
        if (UsesCarry(op)) {
            const unsigned carry  = registers.reg_[63];
            const unsigned width  = op == ADC || op == SBB ? 0x80000000u : 0;
            const bool     borrow = op == SBB || op == SBB32;
            out.Put(0x1200000eu | (carry << 5));
            out.Put(borrow ? 0x6b0e03ffu : 0x710005dfu);
            out.Put(width | (borrow ? 0x7a000000u : 0x3a000000u) | (b << 16) | (a << 5) | d);
            if (ins.destination_ != 63 && (registers.after_[i] & Bit(63))) {
                out.Put((borrow ? 0x1a9f27e0u : 0x1a9f37e0u) | carry);
            }
            continue;
        }

        /*
         * Common binary encodings and scaled memory accesses need only
         * the final register fields. Other operations may need a sequence.
         */
        unsigned binary = 0;
        unsigned access = 0;
        switch (op) {
        case LABEL:
        case NOP:          continue;
        case JUMP:
        case JUMP_ZERO:
        case JUMP_NONZERO: out.Put(0u); continue;
        case RETURN:
            if (a) {
                out.Put(0xaa0003e0u | (a << 16));
            }
            out.Put(0xd65f03c0u);
            continue;
        case SELECT:
            out.Put(0xf100001fu | (d << 5));
            out.Put(0x9a801000u | (b << 16) | (a << 5) | d);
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
            constexpr unsigned kConditions[] = {0, 1, 3, 9, 11, 13};
            const bool         narrow        = op >= EQ32;
            const auto         index =
                static_cast<unsigned>(op) - static_cast<unsigned>(narrow ? EQ32 : EQ);
            out.Put((narrow ? 0x6b00001fu : 0xeb00001fu) | (b << 16) | (a << 5));

            /*
             * A sole adjacent branch can consume NZCV directly. If either
             * successor still needs the Boolean, materialize it with CSET.
             */
            const auto& next = program[i + 1];
            if ((next.opcode_ == JUMP_ZERO || next.opcode_ == JUMP_NONZERO) &&
                next.left_ == ins.destination_ && !(registers.after_[i + 1] & Bit(next.left_))) {
                flags[i + 1] = 0x54000000u | (kConditions[index] ^ (next.opcode_ == JUMP_ZERO));
            } else {
                out.Put(0x9a9f07e0u | ((kConditions[index] ^ 1) << 12) | d);
            }
            continue;
        }
        case UDIV32:   binary = 0x1ac00800; break;
        case SDIV32:   binary = 0x1ac00c00; break;
        case SHL32:    binary = 0x1ac02000; break;
        case LSHR32:   binary = 0x1ac02400; break;
        case ASHR32:   binary = 0x1ac02800; break;
        case ROTR32:   binary = 0x1ac02c00; break;
        case CONSTANT: Literal(out, d, ins.value_); break;
        case MOVE:
            if (a != d) {
                out.Put(0xaa0003e0u | (a << 16) | d);
            }
            break;
        case ADD:      binary = 0x8b000000; break;
        case SUB:      binary = 0xcb000000; break;
        case MUL:      binary = 0x9b007c00; break;
        case AND:      binary = 0x8a000000; break;
        case OR:       binary = 0xaa000000; break;
        case XOR:      binary = 0xca000000; break;
        case UDIV:     binary = 0x9ac00800; break;
        case SDIV:     binary = 0x9ac00c00; break;
        case SHL:      binary = 0x9ac02000; break;
        case LSHR:     binary = 0x9ac02400; break;
        case ASHR:     binary = 0x9ac02800; break;
        case ROTR:     binary = 0x9ac02c00; break;
        case ADD32:    binary = 0x0b000000; break;
        case SUB32:    binary = 0x4b000000; break;
        case MUL32:    binary = 0x1b007c00; break;
        case AND32:    binary = 0x0a000000; break;
        case OR32:     binary = 0x2a000000; break;
        case XOR32:    binary = 0x4a000000; break;
        case LOAD8:    access = 0x39400000; break;
        case LOAD_S8:  access = 0x39800000; break;
        case LOAD16:   access = 0x79400000; break;
        case LOAD_S16: access = 0x79800000; break;
        case LOAD32:   access = 0xb9400000; break;
        case LOAD_S32: access = 0xb9800000; break;
        case LOAD64:   access = 0xf9400000; break;
        case STORE8:   access = 0x39000000; break;
        case STORE16:  access = 0x79000000; break;
        case STORE32:  access = 0xb9000000; break;
        case STORE64:  access = 0xf9000000; break;
        case PREFETCH: {
            constexpr unsigned kHints[] = {1, 4, 2, 0};
            out.Put(0xf9800000u | (a << 5) | kHints[ins.value_ < 3 ? ins.value_ : 3]);
            continue;
        }
        case FENCE: out.Put(0xd5033bbfu); continue;
        default:
            if (!ArithmeticLeaf(out, ins, d, a, b)) {
                return false;
            }
            continue;
        }
        if (access) {
            /*
             * The unsigned displacement is scaled by access size. Keep larger or
             * unaligned offsets on the general path without truncation.
             */
            const unsigned scale  = access >> 30;
            const Word     offset = ins.value_ >> scale;
            if (offset > 4095 || (offset << scale) != ins.value_) {
                return false;
            }
            const bool store = op == STORE8 || op == STORE16 || op == STORE32 || op == STORE64;
            out.Put(access | (static_cast<unsigned>(offset) << 10) | (a << 5) | (store ? b : d));
        }
        if (binary) {
            out.Put(binary | (b << 16) | (a << 5) | d);
        }
    }
    if (!out.data_ || out.size_ > out.capacity_) {
        return false;
    }
    if (targets) {
        for (std::size_t i = 0; i < program.size(); ++i) {
            const auto op = program[i].opcode_;
            if (!IsBranch(op)) {
                continue;
            }
            const auto delta  = static_cast<unsigned>((offsets[targets[i]] - offsets[i]) / 4);
            unsigned   branch = 0x14000000u | (delta & 0x03ffffffu);
            if (op != JUMP) {
                const auto test = (op == JUMP_ZERO ? 0xb4000000u : 0xb5000000u) |
                                  registers.reg_[program[i].left_];
                branch = (flags[i] ? flags[i] : test) | ((delta & 0x7ffffu) << 5);
            }
            std::memcpy(out.data_ + offsets[i], &branch, sizeof(branch));
        }
    }
    return true;
}

}

#endif
