/**
 * @file mips-vector.h
 * @brief Lowers 128-bit frame operations on MIPS32 and MIPS64 without requiring MSA.
 */

#ifndef XOS_ASM_ARCH_MIPS_VECTOR_H
#define XOS_ASM_ARCH_MIPS_VECTOR_H

#include "buffer.h"

#if defined(XOS_ASM_ARCH_MIPS32_FUNCTION_H) || defined(XOS_ASM_ARCH_MIPS64_FUNCTION_H)
namespace XOS::ASM::Detail {

/**
 * @brief Transfers sixteen bytes through an external pointer with no alignment promise.
 * @param out Borrowed instruction stream.
 * @param pointer Byte displacement of the address in the physical stack frame.
 * @param home Byte displacement of the vector in the physical stack frame.
 * @param store True for a write to the external address.
 */
inline void MipsVectorTransfer(Buffer& out, unsigned pointer, unsigned home, bool store) noexcept {
    /*
     * Pre-R6 left/right transfers merge the two parts of an unaligned word.
     * Use native-width pieces and reserve v0 for the address across the loop.
     */
    constexpr bool kWide = kWidth == 8;

    constexpr unsigned kBytes = kWide ? 8 : 4;
    constexpr unsigned kLoad  = kWide ? 0xdfa00000u : 0x8fa00000u;
    constexpr unsigned kSave  = kWide ? 0xffa00000u : 0xafa00000u;
    const unsigned     left =
        store ? (kWide ? 0xb0400000u : 0xa8400000u) : (kWide ? 0x68400000u : 0x88400000u);
    const unsigned right =
        store ? (kWide ? 0xb4400000u : 0xb8400000u) : (kWide ? 0x6c400000u : 0x98400000u);
    out.Put(kLoad | (2u << 16) | pointer);
    if (store) {
        /*
         * An aligned destination needs just one store per register. Place
         * the first load and last store in branch delay slots. The slow
         * path remains valid even when the address crosses a page boundary.
         */
        constexpr unsigned kCount = 16 / kBytes;
        out.Put(0x30440000u | (kBytes - 1));
        out.Put(0x14800000u | (2 * kCount + 1));
        for (unsigned offset = 0; offset < 16; offset += kBytes) {
            out.Put(kLoad | (3u << 16) | (home + offset));
            if (offset + kBytes == 16) {
                out.Put(0x10000000u | (3 * kCount + 1));
            }
            out.Put((kWide ? 0xfc430000u : 0xac430000u) | offset);
        }
    }
    for (unsigned offset = 0; offset < 16; offset += kBytes) {
        if (store) {
            out.Put(kLoad | (3u << 16) | (home + offset));
        }
        out.Put(left | (3u << 16) | (offset + (kBig ? 0 : kBytes - 1)));
        out.Put(right | (3u << 16) | (offset + (kBig ? kBytes - 1 : 0)));
        if (!store) {
            out.Put(kSave | (3u << 16) | (home + offset));
        }
    }
}

/**
 * @brief Emits independent word operations with all results staged before writeback.
 * @param out Borrowed stream, unchanged on failure.
 * @param ins Validated instruction with a register or external memory operand.
 * @return True if the instruction has a direct encoding for this ABI.
 */
[[nodiscard]] inline bool WordVector(Buffer& out, const Instruction& ins) noexcept {
    using enum Opcode;
    if ((ins.value_ & 65535) != VectorLayout(16, 4)) {
        return false;
    }

    /*
     * Logical homes start above the 32-byte outgoing call area. Scalar
     * inputs take their least significant word regardless of byte order.
     */
    constexpr unsigned kLow = kBig ? 4 : 0;
    const unsigned a = 32 + 8 * ins.left_, b = 32 + 8 * ins.right_, d = 32 + 8 * ins.destination_;
    const auto     op = ins.opcode_;
    if (op == V_LOAD || op == V_STORE) {
        MipsVectorTransfer(out, a + (kWidth == 4 ? kLow : 0), op == V_LOAD ? d : b, op == V_STORE);
        return true;
    }

    /*
     * A single load suffices for a broadcast. Copying into a group that
     * contains the scalar source must not change the later lanes.
     */
    if (op == V_SPLAT) {
        out.Put(0x8fa20000u | (a + kLow));
        for (unsigned i = 0; i < 16; i += 4) {
            out.Put(0xafa20000u | (d + i));
        }
        return true;
    }
    if (op == V_SIGN) {
        /*
         * SRL is a word shift on either ABI. Accumulate from lane three
         * to lane zero so that each bit has the same index as its lane.
         */
        out.Put(0x8fa20000u | (a + 12));
        out.Put(0x000217c2u);
        for (unsigned i = 3; i-- > 0;) {
            out.Put(0x8fa30000u | (a + 4 * i));
            out.Put(0x00021040u);
            out.Put(0x00031fc2u);
            out.Put(0x00431025u);
        }
        out.Put(0xafa20000u | (d + kLow));
        out.Put(0xafa00000u | (d + 4 - kLow));
        return true;
    }
    if (op == V_SHUFFLE) {
        /*
         * Validate each index before scaling. The branch delay slot
         * clears the result on an invalid index. Stage all four results
         * so that neither input is overwritten by an early store.
         */
        for (unsigned i = 0; i < 4; ++i) {
            out.Put(0x8fa20000u | (b + 4 * i));
            out.Put(0x2c430004u);
            out.Put(0x10600004u);
            out.Put(0x21u | ((8 + i) << 11));
            out.Put(0x00021080u);
            out.Put(kWidth == 8 ? 0x005d102du : 0x005d1021u);
            out.Put(0x8c400000u | ((8 + i) << 16) | a);
        }
        for (unsigned i = 0; i < 4; ++i) {
            out.Put(0xafa00000u | ((8 + i) << 16) | (d + 4 * i));
        }
        return true;
    }
    if (op == V_EXTRACT || op == V_EXTRACT_SIGNED || op == V_EXTEND || op == V_EXTEND_SIGNED) {
        /*
         * Both source lanes of an extension share one logical home.
         * Stage them together so an in-place widening preserves lane one.
         * N64 can extend as part of LW or LWU and write a full doubleword.
         */
        const bool     extend = op == V_EXTEND || op == V_EXTEND_SIGNED;
        const bool     sign   = op == V_EXTRACT_SIGNED || op == V_EXTEND_SIGNED;
        const unsigned start  = a + (extend ? 0 : 4 * unsigned(ins.value_ >> 16));
        const unsigned load   = kWidth == 8 && !sign ? 0x9fa00000u : 0x8fa00000u;
        const unsigned count  = extend ? 2 : 1;
        for (unsigned i = 0; i < count; ++i) {
            out.Put(load | ((2 + i) << 16) | (start + 4 * i));
        }
        for (unsigned i = 0; i < count; ++i) {
            const unsigned reg = (2 + i) << 16, home = d + 8 * i;
            if constexpr (kWidth == 8) {
                out.Put(0xffa00000u | reg | home);
            } else {
                out.Put(0xafa00000u | reg | (home + kLow));
                if (sign) {
                    out.Put(0x000027c3u | reg);
                }
                out.Put((sign ? 0xafa40000u : 0xafa00000u) | (home + 4 - kLow));
            }
        }
        return true;
    }
#if defined(__mips_hard_float)
    if (op >= V_FADD && op <= V_FDIV) {
        /*
         * Even-numbered registers work with either floating register mode.
         * Keep f0, f2, f4 and f6 live until f8 has supplied the final input.
         */
        const unsigned code = 0x46080000u | (unsigned(op) - unsigned(V_FADD));
        for (unsigned i = 0; i < 4; ++i) {
            out.Put(0xc7a00000u | (i << 17) | (a + 4 * i));
            out.Put(0xc7a80000u | (b + 4 * i));
            out.Put(code | (i << 12) | (i << 7));
        }
        for (unsigned i = 0; i < 4; ++i) {
            out.Put(0xe7a00000u | (i << 17) | (d + 4 * i));
        }
        return true;
    }
#endif

    /*
     * t0..t3 on o32 and a4..a7 on n64 are volatile. Keep one result per
     * register until both source groups have been consumed. Use nontrapping
     * integer arithmetic so overflow wraps at 32 bits.
     */
    constexpr unsigned kBinary[] = {0x21, 0x23, 0x70000002, 0x24, 0x25, 0x26};
    if (op != V_COPY && op != V_INSERT && (op < V_ADD || op > V_XOR)) {
        return false;
    }
    for (unsigned i = 0; i < 4; ++i) {
        const unsigned reg    = 8 + i;
        const unsigned source = op == V_INSERT && i == (ins.value_ >> 16) ? b + kLow : a + 4 * i;
        out.Put(0x8fa00000u | (reg << 16) | source);
        if (op >= V_ADD) {
            out.Put(0x8fa20000u | (b + 4 * i));
            out.Put(
                kBinary[unsigned(op) - unsigned(V_ADD)] | (reg << 21) | (2u << 16) | (reg << 11));
        }
    }
    for (unsigned i = 0; i < 4; ++i) {
        out.Put(0xafa00000u | ((8 + i) << 16) | (d + 4 * i));
    }
    return true;
}

}

#endif

#endif
