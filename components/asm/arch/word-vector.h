/**
 * @file word-vector.h
 * @brief Lowers 128-bit vector operations on frame-based Linux ABIs.
 */

#ifndef XOS_ASM_ARCH_WORD_VECTOR_H
#define XOS_ASM_ARCH_WORD_VECTOR_H

#include "buffer.h"
#include "lane-vector.h"
#if defined(XOS_ASM_ARCH_S390X_FUNCTION_H)
#include "s390x/vector.h"
#endif

namespace XOS::ASM::Detail {

#if (defined(XOS_ASM_ARCH_LOONGARCH64_FUNCTION_H) && defined(__loongarch_sx)) || \
    (defined(XOS_ASM_ARCH_POWERPC64_FUNCTION_H) && defined(__POWER8_VECTOR__) && \
     defined(__VSX__)) ||                                                        \
    (defined(XOS_ASM_ARCH_S390X_FUNCTION_H) && defined(__VX__))

/**
 * @brief Selects a packed operation on two volatile vector registers.
 * @param op Validated operation with four 32-bit lanes.
 * @return Target encoding or zero when the operation needs a helper.
 */
[[nodiscard]] constexpr unsigned VectorEncoding(Opcode op) noexcept {
    using enum Opcode;
#if defined(XOS_ASM_ARCH_LOONGARCH64_FUNCTION_H)
    /*
     * LSX writes vr0 from vr0 and vr1. The floating opcodes occupy a
     * different part of the public enum from the integer operations.
     */
    constexpr unsigned kInteger[] = {
        0x700b0400, 0x700d0400, 0x70850400, 0x71260400, 0x71268400, 0x71270400};
    constexpr unsigned kFloat[] = {0x71308400, 0x71328400, 0x71388400, 0x713a8400};
#elif defined(XOS_ASM_ARCH_POWERPC64_FUNCTION_H)
    /*
     * Use the volatile Altivec registers v0 and v1, also named VSR32 and VSR33.
     */
    constexpr unsigned kInteger[] = {
        0x10000880, 0x10000c80, 0x10000889, 0x10000c04, 0x10000c84, 0x10000cc4};
    constexpr unsigned kFloat[] = {0xf0000a07, 0xf0000a47, 0xf0000a87, 0xf0000ac7};
#else
    /*
     * The z13 vector facility supports word arithmetic. Packed single
     * precision requires a later extension. Use scalar BFP on z13.
     */
    constexpr unsigned kInteger[] = {0x20f3, 0x20f7, 0x20a2, 0x0068, 0x006a, 0x006d};
    constexpr unsigned kFloat[4]{};
#endif
    if (op >= V_ADD && op <= V_XOR) {
        return kInteger[unsigned(op) - unsigned(V_ADD)];
    }
    return op >= V_FADD && op <= V_FDIV ? kFloat[unsigned(op) - unsigned(V_FADD)] : 0;
}

/**
 * @brief Transfers a complete vector between a frame home and a volatile register.
 * @param out Borrowed instruction stream.
 * @param reg Zero for the result or one for the right operand.
 * @param offset Byte offset from the first logical register.
 * @param store Whether to write the vector back to the frame.
 */
inline void VectorSlot(Buffer& out, unsigned reg, unsigned offset, bool store) noexcept {
#if defined(XOS_ASM_ARCH_LOONGARCH64_FUNCTION_H)
    out.Put((store ? 0x2c400060u : 0x2c000060u) | (offset << 10) | reg);
#elif defined(XOS_ASM_ARCH_POWERPC64_FUNCTION_H)
    /*
     * LXVW4X and STXVW4X agree on lane order on either endian variant.
     * Leave the outgoing argument area below the first register home.
     */
    out.Put(0x38800000u | (offset + 112));
    out.Put((store ? 0x7c012719u : 0x7c012619u) | (reg << 21));
#else
    /*
     * Logical register zero starts 160 bytes above r15 on s390x.
     */
    const unsigned displacement = offset + 160;
    out.Bytes(
        {0xe7,
         static_cast<std::uint8_t>(reg << 4),
         static_cast<std::uint8_t>(0xf0 | (displacement >> 8)),
         static_cast<std::uint8_t>(displacement),
         0,
         static_cast<std::uint8_t>(store ? 14 : 6)});
#endif
}

/**
 * @brief Emits a packed operation only when the target enables the required vector facility.
 * @param out Borrowed stream, unchanged when the operation is unsupported.
 * @param ins Validated vector instruction.
 * @return True when the whole operation was emitted.
 */
[[nodiscard]] inline bool WordVector(Buffer& out, const Instruction& ins) noexcept {
    using enum Opcode;

    /*
     * Snapshot both sources before any destination write. This also covers
     * register groups overlapping by one word.
     */
    const auto     op   = ins.opcode_;
    const unsigned left = 8 * ins.left_, right = 8 * ins.right_, dest = 8 * ins.destination_;
    if ((ins.value_ & 65535) != VectorLayout(16, 4)) {
        return false;
    }
#if defined(XOS_ASM_ARCH_POWERPC64_FUNCTION_H)
    /*
     * Contiguous frame lanes retain memory order across both endian ABIs.
     * These scalar forms avoid VSX element numbering and stack scratch space.
     */
    if ((op >= V_EXTRACT && op <= V_SIGN) || (op >= V_EXTEND && op <= V_EXTRACT_SIGNED)) {
        return Lane::Emit(out, ins);
    }
#elif defined(XOS_ASM_ARCH_LOONGARCH64_FUNCTION_H)
    if (op == V_EXTRACT || op == V_EXTRACT_SIGNED || op == V_SIGN) {
        /*
         * LD.W and LD.WU widen directly into a0. VMSKLTZ.W packs the
         * four sign bits into the low word of vr0.
         */
        if (op == V_SIGN) {
            VectorSlot(out, 0, left, false);
            out.Put(0x729c4800u);
            out.Put(0x72f3e004u);
        } else {
            const unsigned lane = unsigned(ins.value_ >> 16);
            const unsigned code = op == V_EXTRACT ? 0x2a800064u : 0x28800064u;
            out.Put(code | ((left + 4 * lane) << 10));
        }
        out.Put(0x29c00064u | (dest << 10));
        return true;
    }
    if (op == V_INSERT || op == V_EXTEND || op == V_EXTEND_SIGNED || op == V_SHUFFLE) {
        /*
         * VSHUF.W wraps large indices. Intersect with the original
         * unsigned range mask so invalid results are exactly zero.
         */
        VectorSlot(out, 0, left, false);
        if (op == V_INSERT) {
            out.Put(0x28800064u | (right << 10));
            out.Put(0x72ebe080u | (unsigned(ins.value_ >> 16) << 10));
        } else if (op == V_SHUFFLE) {
            VectorSlot(out, 1, right, false);
            out.Put(0x72891022u);
            out.Put(0x717b0001u);
            out.Put(0x71260820u);
        } else {
            out.Put(op == V_EXTEND ? 0x730c8000u : 0x73088000u);
        }
        VectorSlot(out, 0, dest, true);
        out.vector_slot_ = ins.destination_;
        return true;
    }
#else
    /*
     * z13 provides packed integer conversion. Keep all four original
     * lanes in v0 until the last scalar insert has read its source.
     */
    if (op == V_EXTRACT || op == V_EXTRACT_SIGNED) {
        ZFrame(out, 0xe320, left + 4 * unsigned(ins.value_ >> 16), op == V_EXTRACT ? 0x16 : 0x14);
        ZFrame(out, 0xe320, dest, 0x24);
        return true;
    }
    if (op == V_INSERT || op == V_EXTEND || op == V_EXTEND_SIGNED) {
        VectorSlot(out, 0, left, false);
        if (op == V_INSERT) {
            ZFrame(out, 0xe700, right + 4, 3 | (unsigned(ins.value_ >> 16) << 12));
        } else {
            out.Bytes(
                {0xe7, 0, 0, 0, 0x20, static_cast<std::uint8_t>(op == V_EXTEND ? 0xd5 : 0xd7)});
        }
        VectorSlot(out, 0, dest, true);
        out.vector_slot_ = ins.destination_;
        return true;
    }
    if (op == V_SHUFFLE) {
        ZShuffle(out, left, right, dest);
        return true;
    }
    if (op == V_SIGN) {
        ZSignMask(out, left, dest);
        return true;
    }
    if (op >= V_FADD && op <= V_FDIV) {
        ZFloat(out, op, left, right, dest);
        return true;
    }
#endif
    if (op == V_LOAD || op == V_STORE) {
        const bool store = op == V_STORE;
        if (store && out.vector_slot_ != ins.right_) {
            VectorSlot(out, 0, right, false);
        }
        out.vector_slot_ = 64;

        /*
         * Keep the external address separate from the frame base. External
         * transfers use forms that do not round the pointer down to 16 bytes.
         */
#if defined(XOS_ASM_ARCH_LOONGARCH64_FUNCTION_H)
        out.Put(0x28c00064u | (left << 10));
        out.Put(store ? 0x2c400080u : 0x2c000080u);
#elif defined(XOS_ASM_ARCH_POWERPC64_FUNCTION_H)
        out.Put(0xe8810000u | (112 + left));
        out.Put(store ? 0x7c002719u : 0x7c002619u);
#else
        const unsigned displacement = 160 + left;
        out.Bytes(
            {0xe3,
             0x20,
             static_cast<std::uint8_t>(0xf0 | (displacement >> 8)),
             static_cast<std::uint8_t>(displacement),
             0,
             4});
        out.Bytes({0xe7, 0, 0x20, 0, 0, static_cast<std::uint8_t>(store ? 14 : 6)});
#endif
        if (store) {
            return true;
        }
    } else if (op == V_COPY) {
        VectorSlot(out, 0, left, false);
    } else if (op == V_SPLAT) {
        /*
         * A scalar broadcast reads the low word, which follows the high
         * word on big-endian ABIs.
         */
#if defined(XOS_ASM_ARCH_LOONGARCH64_FUNCTION_H)
        out.Put(0x30200060u | ((left / 4) << 10));
#elif defined(XOS_ASM_ARCH_POWERPC64_FUNCTION_H)
        out.Put(0x80810000u | (112 + left + (std::endian::native == std::endian::big ? 4 : 0)));
        out.Put(0x7c0401e7u);
        out.Put(0xf0010293u);
#else
        const unsigned displacement = 164 + left;
        out.Bytes(
            {0xe7,
             0,
             static_cast<std::uint8_t>(0xf0 | (displacement >> 8)),
             static_cast<std::uint8_t>(displacement),
             0x20,
             5});
#endif
    } else {
        const unsigned code = VectorEncoding(op);
        if (!code) {
            return false;
        }
        VectorSlot(out, 0, left, false);
        VectorSlot(out, 1, right, false);
#if defined(XOS_ASM_ARCH_S390X_FUNCTION_H)
        out.Bytes(
            {0xe7,
             0,
             0x10,
             0,
             static_cast<std::uint8_t>(code >> 8),
             static_cast<std::uint8_t>(code)});
#else
        out.Put(code);
#endif
    }
    VectorSlot(out, 0, dest, true);
    out.vector_slot_ = ins.destination_;
    return true;
}

#else

/**
 * @brief Attempts lane-wise lowering on targets without a packed vector path.
 * @param out Borrowed instruction stream.
 * @param ins Validated vector instruction.
 * @return True when lane-wise emission completed.
 */
[[nodiscard]] inline bool WordVector(
    [[maybe_unused]] Buffer&            out,
    [[maybe_unused]] const Instruction& ins) noexcept {
#if defined(XOS_ASM_ARCH_POWERPC32_FUNCTION_H) || defined(XOS_ASM_ARCH_SPARC32_FUNCTION_H) || \
    defined(XOS_ASM_ARCH_SPARC64_FUNCTION_H)
    return Lane::Emit(out, ins);
#else
    return false;
#endif
}

#endif

}

#endif
