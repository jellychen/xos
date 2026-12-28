/**
 * @file atomic.h
 * @brief Encodes sequentially consistent AArch64 accesses with acquire and release ordering.
 */

#ifndef XOS_ASM_ARCH_ARM64_ATOMIC_H
#define XOS_ASM_ARCH_ARM64_ATOMIC_H

#include "../buffer.h"

namespace XOS::ASM::Detail {

/**
 * @brief Emits a naturally aligned atomic operation without clobbering aliased inputs.
 * @param out Borrowed native instruction stream.
 * @param op Validated opcode in the four five-operation atomic groups.
 * @param d Result register, also the expected value for compare exchange.
 * @param a Register containing the address.
 * @param b Register supplying the new value or addend.
 */
inline void AtomicLeaf(Buffer& out, Opcode op, unsigned d, unsigned a, unsigned b) noexcept {
    /*
     * The size field counts powers of two from byte to doubleword.
     * LDAR and STLR supply the ordering required by the target ABI.
     */
    const unsigned kind    = AtomicKind(op);
    const unsigned size    = (unsigned(op) - unsigned(Opcode::ATOMIC_LOAD8)) / 5;
    const unsigned address = (size << 30) | (a << 5);
    if (kind == 0) {
        out.Put(0x08dffc00u | address | d);
        return;
    }
    if (kind == 1) {
        out.Put(0x089ffc00u | address | b);
        return;
    }
#if defined(__ARM_FEATURE_ATOMICS)
    /*
     * Use the acquire-release LSE form. A private result prevents CAS
     * or SWP from destroying an address that occupies the same register.
     */
    if (kind == 4) {
        out.Put(0xaa0003eeu | (d << 16));
        out.Put(0x08eefc00u | address | b);
    } else {
        out.Put((kind == 2 ? 0x38e0800eu : 0x38e0000eu) | (b << 16) | address);
    }
    out.Put(0xaa0e03e0u | d);
#else
    /*
     * The baseline exclusive loop keeps the observed value in x13 and
     * the proposed value in x14. Compare only the requested width and
     * retry a failed exclusive store, even for strong compare exchange.
     */
    const unsigned sf = size == 3 ? 0x80000000u : 0;
    if (kind == 4 && size < 2) {
        out.Put((size ? 0x53003c0eu : 0x53001c0eu) | (d << 5));
    }
    out.Put(0x085ffc0du | address);
    if (kind == 4) {
        out.Put(sf | 0x6b0001bfu | ((size < 2 ? 14 : d) << 16));
        out.Put(0x54000081u);
    } else if (kind == 3) {
        out.Put(sf | 0x0b0001aeu | (b << 16));
    }
    out.Put(0x080ffc00u | address | (kind == 3 ? 14 : b));
    out.Put(kind == 4 ? 0x35ffff8fu : kind == 3 ? 0x35ffffafu : 0x35ffffcfu);
    if (kind == 4) {
        /*
         * An unequal comparison jumps directly to CLREX. Successful
         * stores already clear the monitor and skip this instruction.
         */
        out.Put(0x14000002u);
        out.Put(0xd5033f5fu);
    }
    out.Put(0xaa0d03e0u | d);
#endif
}

}

#endif
