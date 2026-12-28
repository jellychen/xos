/**
 * @file integer-leaf.h
 * @brief Register-resident modular arithmetic for single and paired integer ABIs.
 */

#ifndef XOS_ASM_ARCH_INTEGER_LEAF_H
#define XOS_ASM_ARCH_INTEGER_LEAF_H

#include "integer.h"
#include "../opt/registers.h"

#if defined(XOS_ASM_ARCH_AAPCS32_FUNCTION_H)
#include "arm-registers.h"
#elif defined(XOS_ASM_ARCH_RISCV_FUNCTION_H)
#include "riscv-arithmetic.h"
#elif defined(XOS_ASM_ARCH_X86_FUNCTION_H)
#include "x86/registers.h"
#include "x86/sse2.h"
#else
#include "word-registers.h"
#endif

#if defined(XOS_ASM_ARCH_WORD_FUNCTION_H) || defined(XOS_ASM_ARCH_AAPCS32_FUNCTION_H) || \
    defined(XOS_ASM_ARCH_RISCV_FUNCTION_H) || defined(XOS_ASM_ARCH_X86_FUNCTION_H)

namespace XOS::ASM::Detail {

namespace IntegerLeaf {
using enum Opcode;

/**
 * @brief Keep both halves of a logical word in one color.
 * @param out Borrowed buffer receiving native instruction bytes.
 * @param color Assigned physical register group.
 * @param value Full unsigned word to materialize.
 */
inline void Constant(Buffer& out, unsigned color, Word value) noexcept {
    Literal(out, Low(color), value);
    if constexpr (kPaired) {
        Literal(out, High(color), value >> 32);
    }
}

/**
 * @brief Copy between distinct register groups with a logical OR.
 * @param out Borrowed buffer receiving native instruction bytes.
 * @param d Destination register.
 * @param a Left input register.
 */
inline void Copy(Buffer& out, unsigned d, unsigned a) noexcept {
    if (a != d) {
        Binary(out, 3, d, a, a, false);
    }
}

}

/**
 * @brief Emit forward and backward direct branches into bounded private scratch.
 * @param out Discardable scratch buffer used only when emission succeeds.
 * @param program Validated instruction sequence borrowed for this call.
 * @param targets Resolved label indices, null when the program has no branches.
 * @return True for a complete function that fits the output buffer.
 */
inline bool
Leaf(Buffer& out, std::span<const Instruction> program, const std::size_t* targets) noexcept {
    using namespace IntegerLeaf;
    using enum Opcode;
    LeafRegisters registers;
    EnterLeaf(out);
    Word available = (Bit(kColors) - 1) & ~Word{15};
#if defined(XOS_ASM_ARCH_POWERPC32_FUNCTION_H)
    /*
     * Five pairs total. Allow a temporary to reuse a dead argument pair.
     */
    available |= 15;
#endif
    Word vectorMask = 0;
#if defined(XOS_ASM_ARCH_X86_FUNCTION_H)
    for (const auto& ins : program) {
        if (ins.opcode_ >= V_COPY) {
            /*
             * XMM0..3 hold arguments or dead argument replacements. Leave
             * XMM4..5 for vectors, and XMM6..7 for transient operands.
             */
            available  = 15;
            vectorMask = Sse2::kVectorMask;
            break;
        }
    }
#endif
    const auto initialize = [&](unsigned color, bool vector) {
        if (vector) {
#if defined(XOS_ASM_ARCH_X86_FUNCTION_H)
            Sse2::Op(out, 0xef, color, color);
#endif
        } else {
            Constant(out, color, 0);
        }
    };
    if (!registers.Assign(program, targets, available, vectorMask, initialize)) {
        return false;
    }
#if defined(XOS_ASM_ARCH_POWERPC64_FUNCTION_H)
    const bool ctr   = CanUseCTR(program, targets);
    const auto latch = program.size() - 2;
#endif
    std::size_t offsets[LeafRegisters::limit_];
    for (std::size_t i = 0; i < program.size(); ++i) {
#if defined(XOS_ASM_ARCH_POWERPC64_FUNCTION_H)
        if (ctr && i == targets[latch]) {
            /*
             * mtctr
             */
            out.Put(0x7c0903a6u | (Low(registers.reg_[program[latch].left_]) << 21));
        }
        if (ctr && i == latch - 1) {
            continue;
        }
        if (ctr && i == latch) {
            const auto delta = static_cast<unsigned>(offsets[targets[i]] - out.size_);

            /*
             * bdnz
             */
            out.Put(0x42000000u | (delta & 0xfffc));
            continue;
        }
#endif
        offsets[i]      = out.size_;
        const auto& ins = program[i];
        auto        a = registers.reg_[ins.left_], b = registers.reg_[ins.right_];
        const auto  d = registers.reg_[ins.destination_];
#if defined(XOS_ASM_ARCH_X86_FUNCTION_H)
        if (ins.opcode_ >= V_COPY) {
            if (!Sse2::Emit(out, ins, registers)) {
                return false;
            }
            continue;
        }
        if (registers.vector_bases_ && LeafRegisters::CanExtract(ins.opcode_)) {
            a = Sse2::WordSource(out, registers, ins.left_, 6);
            if (ins.opcode_ != RETURN && ins.opcode_ != MOVE) {
                b = Sse2::WordSource(out, registers, ins.right_, 7);
            }
        }
#endif
        switch (ins.opcode_) {
        case LABEL:
        case NOP:          break;
        case JUMP:
        case JUMP_ZERO:
        case JUMP_NONZERO: BranchLeaf(out, ins.opcode_, a, out.size_); break;
        case RETURN:       ReturnLeaf(out, a); break;
        case CONSTANT:     Constant(out, d, ins.value_); break;
        case MOVE:
            Copy(out, Low(d), Low(a));
            if constexpr (kPaired) {
                Copy(out, High(d), High(a));
            }
            break;
        default: {
#if defined(XOS_ASM_ARCH_RISCV_FUNCTION_H)
            if (Arithmetic(out, ins.opcode_, d, a, b)) {
                break;
            }
#endif
            const auto op = IntegerOp(ins.opcode_);
            if (op >= 5 || (!kPaired && ins.opcode_ >= ADD32)) {
                return false;
            }
            Binary(out, op, Low(d), Low(a), Low(b), false);
            if constexpr (kPaired) {
                if (ins.opcode_ >= ADD32) {
                    Literal(out, High(d), 0);
                } else {
                    Binary(out, op, High(d), High(a), High(b), true);
                }
            }
        }
        }
    }
    if (!out.data_ || !out.valid_ || out.size_ > out.capacity_) {
        return false;
    }
#if defined(XOS_ASM_ARCH_POWERPC64_FUNCTION_H)
    if (ctr) {
        /*
         * The only edge was emitted directly.
         */
        return true;
    }
#endif
    for (std::size_t i = 0; i < program.size(); ++i) {
        const auto& ins = program[i];
        if (IsBranch(ins.opcode_)) {
            Buffer patch{out.data_, out.size_, offsets[i]};
            BranchLeaf(patch, ins.opcode_, registers.reg_[ins.left_], offsets[targets[i]]);
            if (!patch.valid_ || patch.size_ != offsets[i + 1]) {
                return false;
            }
        }
    }
    return true;
}

}
#endif

#endif
