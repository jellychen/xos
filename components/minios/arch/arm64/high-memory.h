/**
 * @file high-memory.h
 * @brief Geometry for privileged direct mappings beyond the initial GiB of Arm virt RAM.
 */

#ifndef MINIOS_ARCH_ARM64_HIGH_MEMORY_H
#define MINIOS_ARCH_ARM64_HIGH_MEMORY_H

#include "arch/arm64/mmu.h"

namespace XOS::MiniOS::Detail {

namespace HighMemory {

/*
 * A 2 TiB bank beginning at 1 GiB requires 42 physical address bits.
 * Each high block stores its own counters in its first few pages.
 */
constexpr uintptr_t kBlock     = 1ull << 30;
constexpr uintptr_t kFirst     = 2 * kBlock;
constexpr uintptr_t kLimit     = kBlock + (2ull << 40);
constexpr uintptr_t kRootSpan  = 1ull << 39;
constexpr uintptr_t kFrameMask = 0x0000fffffffff000ull;

/**
 * @brief Applies page alignment and both board and processor address ceilings.
 * @param end Exclusive limit from the firmware reservation walk.
 * @param range ID_AA64MMFR0_EL1.PARange encoding.
 * @return First address unavailable to the direct mapping.
 */
[[nodiscard]] constexpr uintptr_t Limit(uintptr_t end, unsigned range) noexcept {
    constexpr unsigned widths[] = {32, 36, 40, 42, 44, 48, 52};
    const auto         cpu      = uintptr_t{1} << (range < 7 ? widths[range] : 32);
    const auto         ceiling  = cpu < kLimit ? cpu : kLimit;
    return (end < ceiling ? end : ceiling) & ~(kUserPage - 1);
}

/**
 * @brief Excludes every root entry that can be replaced by a user address space.
 * @param base Physical base of a GiB block.
 * @return True if the block can retain an identical privileged mapping in every process.
 */
[[nodiscard]] constexpr bool Usable(uintptr_t base) noexcept {
    return base >= kFirst && base < kLimit && base != kCompatUserBase && base != kUserBase &&
           (base < kExtendedMapStart || base >= kNativeStackEnd);
}

/**
 * @brief Computes payload space without touching the bank's reference metadata.
 * @param base Aligned block base.
 * @param limit Page-aligned exclusive RAM bound.
 * @return Usable page count after local metadata and user aperture exclusions.
 */
[[nodiscard]] constexpr size_t Payload(uintptr_t base, uintptr_t limit) noexcept {
    if (!Usable(base) || limit <= base) {
        return 0;
    }
    const size_t pages    = (limit - base < kBlock ? limit - base : kBlock) / kUserPage;
    const size_t metadata = (pages * sizeof(uint32_t) + kUserPage - 1) / kUserPage;
    return pages - metadata;
}

}  // namespace HighMemory

}  // namespace XOS::MiniOS::Detail

#endif
