/**
 * @file word-function.h
 * @brief Shares register-home emission across integer ABIs with contiguous argument registers.
 */

#ifndef XOS_ASM_ARCH_WORD_FUNCTION_H
#define XOS_ASM_ARCH_WORD_FUNCTION_H

#include "buffer.h"
#include "../operation.h"

#if defined(XOS_ASM_ARCH_ALPHA64_FUNCTION_H) || defined(XOS_ASM_ARCH_LOONGARCH64_FUNCTION_H) || \
    defined(XOS_ASM_ARCH_MIPS32_FUNCTION_H) || defined(XOS_ASM_ARCH_MIPS64_FUNCTION_H) ||       \
    defined(XOS_ASM_ARCH_POWERPC32_FUNCTION_H) || defined(XOS_ASM_ARCH_POWERPC64_FUNCTION_H) || \
    defined(XOS_ASM_ARCH_S390X_FUNCTION_H) || defined(XOS_ASM_ARCH_SPARC32_FUNCTION_H) ||       \
    defined(XOS_ASM_ARCH_SPARC64_FUNCTION_H)
namespace XOS::ASM::Detail {

/**
 * @brief Returns one machine fragment in the target's argument order.
 * @param value Full register bits.
 * @param offset Byte position within the logical register.
 * @return One native fragment.
 */
inline Word Part(Word value, unsigned offset) noexcept {
    if constexpr (kWidth == 8) {
        return value;
    }
    return static_cast<std::uint32_t>(value >> ((kBig ? 4 - offset : offset) * 8));
}

/**
 * @brief Encodes explicit transfers and calls specialized operations using the host ABI.
 * @param out Native stream.
 * @param ins Validated instruction.
 * @param target Byte offset for a label reference.
 */
inline void Emit(Buffer& out, const Instruction& ins, std::size_t target) noexcept {
    /*
     * Frame offsets are in bytes and independent of the machine register width.
     */
    const auto     op     = ins.opcode_;
    const unsigned source = ins.left_ * 8;
    const unsigned dest   = ins.destination_ * 8;
    switch (op) {
    case Opcode::NOP:
    case Opcode::LABEL:        return;
    case Opcode::JUMP:
    case Opcode::JUMP_ZERO:
    case Opcode::JUMP_NONZERO: Branch(out, op, source, target); return;
    case Opcode::RETURN:
        for (unsigned i = 0; i < 8; i += kWidth) {
            Slot(out, kResult + i / kWidth, source + i, false);
        }
        Finish(out, false);
        return;
    case Opcode::TAIL_CALL:
        Slot(out, kTarget, ins.right_ * 8 + (kWidth == 4 && kBig ? 4 : 0), false);
        for (unsigned i = 0; i < 32; i += kWidth) {
            TailArgument(out, i, source + i);
        }
        Finish(out, true);
        return;
    case Opcode::CONSTANT:
    case Opcode::MOVE:
        for (unsigned i = 0; i < 8; i += kWidth) {
            if (op == Opcode::MOVE) {
                Slot(out, kResult, source + i, false);
            } else {
                Literal(out, kResult, Part(ins.value_, i));
            }
            Slot(out, kResult, dest + i, true);
        }
        return;
    default:
        /*
         * All indirect addresses are fixed during compilation, never looked up by opcode at
         * runtime.
         */
        FrameAddress(out);
        Literal(out, kFirst + 1, Pack(ins));
        for (unsigned i = 0; i < 8; i += kWidth) {
            Literal(out, kFirst + 2 + i / kWidth, Part(ins.value_, i));
        }
        Literal(out, kTarget, reinterpret_cast<Word>(Resolve(op)));
        CallHelper(out);
    }
}

}

#endif

#endif
