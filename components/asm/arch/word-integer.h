/**
 * @file word-integer.h
 * @brief Integer fast paths for the shared register-home emitter.
 */

#ifndef XOS_ASM_ARCH_WORD_INTEGER_H
#define XOS_ASM_ARCH_WORD_INTEGER_H

#include "integer.h"

#if defined(XOS_ASM_ARCH_WORD_FUNCTION_H)

namespace XOS::ASM::Detail {

/**
 * @brief Use only caller-saved temporaries. No ABI calls or helper addresses.
 * @param out Borrowed buffer receiving native instruction bytes.
 * @param ins Validated instruction to lower.
 * @return True when no helper call is needed.
 */
inline bool WordInteger(Buffer& out, const Instruction& ins) noexcept {
    /*
     * SPARC uses outgoing registers. On the other ABIs, reuse the result
     * register for the left operand and reserve the next argument for the right.
     */
    constexpr unsigned kLeft  = kFirst == 8 ? 8 : kResult;
    constexpr unsigned kRight = kFirst + 1;
    const auto         slot   = [&](unsigned reg, unsigned offset, bool save) {
        Slot(out, reg, offset, save);
    };
#if defined(XOS_ASM_ARCH_MIPS32_FUNCTION_H) || defined(XOS_ASM_ARCH_POWERPC32_FUNCTION_H) || \
    defined(XOS_ASM_ARCH_SPARC32_FUNCTION_H)
    return PairedInteger(
        ins,
        kBig,
        kLeft,
        kRight,
        slot,
        [&](unsigned op, bool high) {
#if defined(XOS_ASM_ARCH_MIPS32_FUNCTION_H)
            /*
             * v0, a1. SLTU computes borrow before SUBU, carry after ADDU.
             */
            constexpr unsigned kOps[] = {
                0x00451021, 0x00451023, 0x00451024, 0x00451025, 0x00451026};
            if (!high && op == 1) {
                out.Put(0x0045302bu);
            }
            out.Put(kOps[op]);
            if (!high && op == 0) {
                out.Put(0x0045302bu);
            } else if (high && op < 2) {
                out.Put(op == 0 ? 0x00461021u : 0x00461023u);
            }
#elif defined(XOS_ASM_ARCH_POWERPC32_FUNCTION_H)
            /*
             * ADDC/ADDE and SUBFC/SUBFE use XER.CA. SUBF reverses its operands.
             */
            constexpr unsigned kOps[] = {
                0x7c632014, 0x7c641810, 0x7c632038, 0x7c632378, 0x7c632278};
            out.Put(kOps[op] | (high && op < 2 ? 0x100u : 0u));
#else
            /*
             * ADDcc/SUBcc and ADDX/SUBX on %o0,%o1.
             */
            constexpr unsigned kOps[] = {
                0x90820009, 0x90a20009, 0x900a0009, 0x90120009, 0x901a0009};
            out.Put(kOps[op] - (high && op < 2 ? 0x00400000u : 0u));
#endif
        },
        [&] { Literal(out, kLeft, 0); });
#else
    const auto op = IntegerOp(ins.opcode_);
    if (op >= 5) {
        return false;
    }
    slot(kLeft, 8 * ins.left_, false);
    slot(kRight, 8 * ins.right_, false);
    const bool narrow = ins.opcode_ >= Opcode::ADD32;
#if defined(XOS_ASM_ARCH_LOONGARCH64_FUNCTION_H)
    constexpr unsigned kOps[] = {0x00109484, 0x00119484, 0x00149484, 0x00151484, 0x00159484};
    out.Put(kOps[op]);
    if (narrow) {
        /*
         * BSTRPICK.D a0,a0,31,0
         */
        out.Put(0x00df0084u);
    }
#elif defined(XOS_ASM_ARCH_MIPS64_FUNCTION_H)
    constexpr unsigned kOps[] = {0x0045102d, 0x0045102f, 0x00451024, 0x00451025, 0x00451026};
    out.Put(kOps[op]);
    if (narrow) {
        /*
         * DSLL32 / DSRL32
         */
        out.Put(0x0002103cu);
        out.Put(0x0002103eu);
    }
#elif defined(XOS_ASM_ARCH_POWERPC64_FUNCTION_H)
    constexpr unsigned kOps[] = {0x7c632214, 0x7c641850, 0x7c632038, 0x7c632378, 0x7c632278};
    out.Put(kOps[op]);
    if (narrow) {
        /*
         * CLRLDI r3,r3,32
         */
        out.Put(0x78630020u);
    }
#elif defined(XOS_ASM_ARCH_S390X_FUNCTION_H)
    constexpr std::uint8_t kOps[] = {0x08, 0x09, 0x80, 0x81, 0x82};
    out.Bytes({0xb9, kOps[op], 0, 0x23});
    if (narrow) {
        out.Bytes({0xb9, 0x16, 0, 0x22});
    }
#elif defined(XOS_ASM_ARCH_SPARC64_FUNCTION_H)
    constexpr unsigned kOps[] = {0x90020009, 0x90220009, 0x900a0009, 0x90120009, 0x901a0009};
    out.Put(kOps[op]);
    if (narrow) {
        /*
         * SRL %o0,0,%o0
         */
        out.Put(0x91322000u);
    }
#endif
    slot(kLeft, 8 * ins.destination_, true);
    return true;
#endif
}

}

#endif

#endif
