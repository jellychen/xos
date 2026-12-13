/**
 * @file leaf.h
 * @brief Emits stack-free AArch64 arithmetic using only caller-saved registers.
 */

#ifndef XOS_ASM_ARCH_ARM64_LEAF_H
#define XOS_ASM_ARCH_ARM64_LEAF_H

#include "function.h"

namespace XOS::ASM::Detail {

/**
 * @brief Emits straight-line code when all values fit in x0 through x15.
 * @param out Empty stream that can be discarded on failure.
 * @param program Validated function.
 * @return True when the entire function fits the register-only subset.
 */
inline bool
Leaf(Buffer& out, std::span<const Instruction> program, bool extended = false) noexcept {
    /*
     * Only input registers are live on entry. Other reads require the normal zeroed frame.
     */
    unsigned defined = 15;
    out.Put(0xd503245fu);
    for (const auto& ins : program) {
        const unsigned a = ins.left_;
        const unsigned b = ins.right_;
        const unsigned d = ins.destination_;
        if (a >= 16 || b >= 16 || d >= 16 || !(defined & (1u << a)) || !(defined & (1u << b))) {
            return false;
        }
        unsigned binary = 0;
        unsigned access = 0;
        using enum Opcode;
        switch (ins.opcode_) {
        case NOP: continue;
        case RETURN:
            if (a) {
                out.Put(0xaa0003e0u | (a << 16));
            }
            out.Put(0xd65f03c0u);
            return true;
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
        default:       return false;
        }
        if (access) {
            /*
             * The unsigned displacement is scaled by access size. Keep larger or
             * unaligned offsets on the general path without truncation.
             */
            const auto     op     = ins.opcode_;
            const unsigned scale  = access >> 30;
            const Word     offset = ins.value_ >> scale;
            if ((!extended && (ins.value_ ||
                               (op != LOAD32 && op != STORE32 && op != LOAD64 && op != STORE64))) ||
                offset > 4095 || (offset << scale) != ins.value_) {
                return false;
            }
            const bool store = op == STORE8 || op == STORE16 || op == STORE32 || op == STORE64;
            out.Put(access | (static_cast<unsigned>(offset) << 10) | (a << 5) | (store ? b : d));
            if (store) {
                continue;
            }
        }
        if (binary) {
            if (!extended && ins.opcode_ >= ADD32) {
                return false;
            }
            out.Put(binary | (b << 16) | (a << 5) | d);
        }
        defined |= 1u << d;
    }
    return false;
}

}

#endif
