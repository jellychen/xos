/**
 * @file sse2.h
 * @brief Four-lane SSE2 lowering for i386 and AMD64 register leaves.
 */

#ifndef XOS_ASM_ARCH_X86_SSE2_H
#define XOS_ASM_ARCH_X86_SSE2_H

#include "../buffer.h"
#include "../../opt/registers.h"

#include <utility>

namespace XOS::ASM::Detail::Sse2 {

/**
 * @brief ABI word size, scalar color map and volatile XMM mask after reserving temporaries.
 */
#if defined(XOS_ASM_ARCH_X86_64_FUNCTION_H)
constexpr bool kWide = true;
#if defined(_WIN32) || defined(__CYGWIN__)
/*
 * XMM6 and above are nonvolatile on Windows.
 */
constexpr unsigned kGpr[]      = {1, 2, 8, 9, 10, 11};
constexpr Word     kVectorMask = 0x38;
#else
constexpr unsigned kGpr[]      = {7, 6, 2, 1, 8, 9, 10, 11};
constexpr Word     kVectorMask = 0xf8;
#endif
#else
/*
 * i386 keeps words in the low halves of XMM0..3 on the vector path.
 */
constexpr bool     kWide       = false;
constexpr Word     kVectorMask = 0x30;
constexpr unsigned kGpr[]      = {0, 1, 2, 3};
#endif
/**
 * @brief Two XMM temporaries outside the vector allocation mask.
 */
constexpr unsigned kScratch = kWide ? 0 : 6, kOther = kScratch + 1;

/**
 * @brief Register ModRM, or simple indirect through a GPR other than SP/BP.
 * @param out Borrowed buffer receiving native instruction bytes.
 * @param opcode Instruction byte following the escape prefix.
 * @param reg Register or extension in the ModRM reg field.
 * @param rm Register or base in the ModRM r/m field.
 * @param prefix Mandatory prefix byte, or zero to omit it.
 * @param word Whether a 64-bit general register requires REX.W.
 * @param memory True for a simple indirect operand without a displacement.
 */
inline void Op(
    Buffer&  out,
    unsigned opcode,
    unsigned reg,
    unsigned rm,
    unsigned prefix = 0x66,
    bool     word   = false,
    bool     memory = false) noexcept {
    if (prefix) {
        out.Put(static_cast<std::uint8_t>(prefix));
    }
    if (word || rm >= 8 || reg >= 8) {
        out.Put(static_cast<std::uint8_t>(0x40 | (word ? 8 : 0) | ((reg >> 3) << 2) | (rm >> 3)));
    }
    out.Bytes(
        {0x0f,
         static_cast<std::uint8_t>(opcode),
         static_cast<std::uint8_t>((memory ? 0 : 0xc0) | ((reg & 7) << 3) | (rm & 7))});
}

/**
 * @brief Copies a register unless the source already occupies the destination.
 * @param out Borrowed buffer receiving native instruction bytes.
 * @param d Destination register.
 * @param a Left input register.
 */
inline void Copy(Buffer& out, unsigned d, unsigned a) noexcept {
    if (d != a) {
        Op(out, 0x6f, d, a);
    }
}

/**
 * @brief Permutes four 32-bit lanes according to an immediate selector.
 * @param out Borrowed buffer receiving native instruction bytes.
 * @param d Destination register.
 * @param a Left input register.
 * @param lanes Four packed two-bit source indices.
 */
inline void Shuffle(Buffer& out, unsigned d, unsigned a, unsigned lanes) noexcept {
    Op(out, 0x70, d, a);
    out.Put(static_cast<std::uint8_t>(lanes));
}

/**
 * @brief Pull one 64-bit half into a GPR or a zero-extended i386 word register.
 * @param out Borrowed buffer receiving native instruction bytes.
 * @param regs Register assignment borrowed from the current leaf.
 * @param slot Logical register holding the requested half.
 * @param scratch Volatile destination for an extracted word.
 * @return Register carrying the requested word, possibly the supplied scratch register.
 */
inline unsigned
WordSource(Buffer& out, const LeafRegisters& regs, unsigned slot, unsigned scratch) noexcept {
    const bool high = (regs.vector_bases_ << 1) & Bit(slot);
    if (!high && !(regs.vector_bases_ & Bit(slot))) {
        return kGpr[regs.reg_[slot]];
    }
    unsigned src = regs.reg_[slot - high];
    if (high) {
        const auto temp = kWide ? kScratch : scratch;
        Shuffle(out, temp, src, 0xee);
        src = temp;
    }
    if constexpr (kWide) {
        Op(out, 0x7e, src, scratch, 0x66, true);
    } else {
        Op(out, 0x7e, scratch, src, 0xf3);
    }
    return scratch;
}

/**
 * @brief Materialize a scalar input in the low half of a vector.
 * @param out Borrowed buffer receiving native instruction bytes.
 * @param d Destination register.
 * @param color Assigned physical register group.
 */
inline void Input(Buffer& out, unsigned d, unsigned color) noexcept {
    if constexpr (kWide) {
        Op(out, 0x6e, d, kGpr[color], 0x66, true);
    } else {
        Op(out, 0x7e, d, color, 0xf3);
    }
}

/**
 * @brief Combines two adjacent argument words in their original byte order.
 * @param out Borrowed buffer receiving native instruction bytes.
 * @param d Destination register.
 * @param color Assigned physical register group.
 */
inline void Join(Buffer& out, unsigned d, unsigned color) noexcept {
    Input(out, d, color);
    if constexpr (kWide) {
        Input(out, kOther, color + 1);
        Op(out, 0x6c, d, kOther);
    } else {
        /*
         * On i386 both operands already occupy XMM registers. PUNPCKLQDQ
         * can merge the second word without an extra temporary.
         */
        Op(out, 0x6c, d, color + 1);
    }
}

/**
 * @brief Form all four low products from the even and odd PMULUDQ results.
 * @param out Borrowed buffer receiving native instruction bytes.
 * @param d Destination register.
 * @param a Left input register.
 * @param b Right input register.
 */
inline void Multiply(Buffer& out, unsigned d, unsigned a, unsigned b) noexcept {
    Shuffle(out, kScratch, a, 0xf5);
    Shuffle(out, kOther, b, 0xf5);
    Op(out, 0xf4, kScratch, kOther);
    if (d == b) {
        std::swap(a, b);
    }
    Copy(out, d, a);
    Op(out, 0xf4, d, b);
    Shuffle(out, d, d, 0x88);
    Shuffle(out, kScratch, kScratch, 0x88);
    Op(out, 0x62, d, kScratch);
}

/**
 * @brief Compare whole 32-bit indices to avoid wrapping out-of-range shuffles.
 * @param out Borrowed buffer receiving native instruction bytes.
 * @param d Destination register.
 * @param a Left input register.
 * @param b Right input register.
 */
inline void Permute(Buffer& out, unsigned d, unsigned a, unsigned b) noexcept {
    /*
     * XMM2 is reserved on AMD64. Save the corresponding pinned i386 argument.
     */
    if constexpr (!kWide) {
        out.Bytes({0x83, 0xec, 0x10, 0xf3, 0x0f, 0x7f, 0x14, 0x24});
    }
    for (unsigned i = 0; i < 4; ++i) {
        if (!i) {
            Op(out, 0xef, kOther, kOther);
        } else {
            out.Bytes({0xb8});
            out.Put(i);
            Op(out, 0x6e, kOther, 0);
            Shuffle(out, kOther, kOther, 0);
        }
        Op(out, 0x76, kOther, b);
        Shuffle(out, kScratch, a, 0x55 * i);
        Op(out, 0xdb, kScratch, kOther);
        if (!i) {
            Copy(out, 2, kScratch);
        } else {
            Op(out, 0xeb, 2, kScratch);
        }
    }
    Copy(out, d, 2);
    if constexpr (!kWide) {
        out.Bytes({0xf3, 0x0f, 0x6f, 0x14, 0x24, 0x83, 0xc4, 0x10});
    }
}

/**
 * @brief Emits a complete 128-bit SSE2 operation using only volatile scratch registers.
 * @param out Borrowed buffer receiving native instruction bytes.
 * @param ins Validated instruction to lower.
 * @param regs Register assignment borrowed from the current leaf.
 * @return True if the operation was fully encoded.
 */
inline bool Emit(Buffer& out, const Instruction& ins, const LeafRegisters& regs) noexcept {
    using enum Opcode;
    const auto     op = ins.opcode_;
    const unsigned a = regs.reg_[ins.left_], b = regs.reg_[ins.right_],
                   d    = regs.reg_[ins.destination_];
    const unsigned lane = unsigned(ins.value_ >> 16);
    unsigned       code;
    switch (op) {
    case V_LOAD:
    case V_STORE: {
        unsigned base = 0;
        if constexpr (kWide) {
            base = kGpr[a];
        } else {
            /*
             * movd eax, xmmA
             */
            Op(out, 0x7e, a, 0);
        }
        if (op == V_LOAD) {
            Op(out, 0x6f, d, base, 0xf3, false, true);
        } else {
            if (ins.right_ < 3) {
                Join(out, kScratch, b);
            }
            Op(out, 0x7f, ins.right_ < 3 ? kScratch : b, base, 0xf3, false, true);
        }
        return true;
    }
    case V_COPY:
        if (ins.left_ < 3) {
            Join(out, d, a);
        } else {
            Copy(out, d, a);
        }
        return true;
    case V_SPLAT:
        if constexpr (kWide) {
            Op(out, 0x6e, d, kGpr[a]);
            Shuffle(out, d, d, 0);
        } else {
            Shuffle(out, d, a, 0);
        }
        return true;
    case V_EXTRACT:
    case V_EXTRACT_SIGNED:
    case V_SIGN:           {
        const unsigned dest = kWide ? kGpr[d] : 0;
        if (op == V_SIGN) {
            /*
             * MOVMSKPS uses the opposite ModRM direction.
             */
            Op(out, 0x50, dest, a, 0);
        } else {
            Shuffle(out, kScratch, a, 0x55 * lane);
            Op(out, 0x7e, kScratch, dest);
        }
        if constexpr (kWide) {
            if (op == V_EXTRACT_SIGNED) {
                out.Bytes(
                    {static_cast<std::uint8_t>(dest >= 8 ? 0x4d : 0x48),
                     0x63,
                     static_cast<std::uint8_t>(0xc0 | ((dest & 7) * 9))});
            }
        } else {
            Op(out, 0x6e, d, 0);
            if (op == V_EXTRACT_SIGNED) {
                Copy(out, kScratch, d);
                Op(out, 0x72, 4, kScratch);
                out.Put(std::uint8_t{31});
                Op(out, 0x62, d, kScratch);
            }
        }
        return true;
    }
    case V_INSERT:
        Copy(out, d, a);
        if constexpr (kWide) {
            out.Bytes(
                {static_cast<std::uint8_t>(kGpr[b] >= 8 ? 0x44 : 0x40),
                 0x89,
                 static_cast<std::uint8_t>(0xc0 | ((kGpr[b] & 7) << 3))});
        } else {
            Op(out, 0x7e, b, 0);
        }
        Op(out, 0xc4, d, 0);
        out.Bytes({static_cast<std::uint8_t>(lane * 2), 0xc1, 0xe8, 16});
        Op(out, 0xc4, d, 0);
        out.Put(static_cast<std::uint8_t>(lane * 2 + 1));
        return true;
    case V_EXTEND:
    case V_EXTEND_SIGNED:
        Op(out, 0xef, kScratch, kScratch);
        if (op == V_EXTEND_SIGNED) {
            Op(out, 0x66, kScratch, a);
        }
        Copy(out, d, a);
        Op(out, 0x62, d, kScratch);
        return true;
    case V_SHUFFLE: Permute(out, d, a, b); return true;
    case V_MUL:     Multiply(out, d, a, b); return true;
    case V_ADD:     code = 0xfe; break;
    case V_SUB:     code = 0xfa; break;
    case V_AND:     code = 0xdb; break;
    case V_OR:      code = 0xeb; break;
    case V_XOR:     code = 0xef; break;
    case V_FADD:    code = 0x58; break;
    case V_FSUB:    code = 0x5c; break;
    case V_FMUL:    code = 0x59; break;
    case V_FDIV:    code = 0x5e; break;
    default:        return false;
    }

    /*
     * Preserve operand order, including the NaN operands of floating arithmetic.
     */
    const unsigned result = d == b && a != b ? kScratch : d;
    Copy(out, result, a);
    Op(out, code, result, b, op >= V_FADD ? 0 : 0x66);
    Copy(out, d, result);
    return true;
}

}
#endif
