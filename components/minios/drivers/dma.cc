/**
 * @file dma.cc
 * @brief Board-specific allocation behind the direct DMA interface.
 */

#include "drivers/dma.h"

#include "kernel/frame-allocator.h"
#if defined(MINIOS_HAS_POSIX)
#include "arch/arm64/physical-pages.h"
#endif

namespace XOS::MiniOS::Detail {

bool SupportsDmaMask(uint64_t mask) noexcept {
    if (!mask || (mask & (mask + 1))) {
        return false;
    }
#if defined(MINIOS_HAS_POSIX) || (!__STDC_HOSTED__ && (defined(__i386__) || defined(__x86_64__)))

    /*
     * Arm virt and PC expose the kernel frame pool through low identity mappings.
     */
    return mask >= UINT32_MAX;
#elif __STDC_HOSTED__
    return mask >= UINTPTR_MAX;
#else

    /*
     * Other boards have not yet defined a DMA translation or cache policy.
     */
    return false;
#endif
}

uintptr_t ClaimDmaFrame(uint64_t mask) noexcept {
    if (!SupportsDmaMask(mask)) {
        return 0;
    }
#if defined(MINIOS_HAS_POSIX)
    const uintptr_t frame = ClaimPhysicalPage();
#else
    const uintptr_t frame = ClaimKernelFrame();
#endif
    if (frame) {
        if (frame > mask - (kPageSize - 1)) {
            ReleaseDmaFrame(frame);
            return 0;
        }
        __builtin_memset(reinterpret_cast<void*>(frame), 0, kPageSize);
    }
    return frame;
}

void ReleaseDmaFrame(uintptr_t frame) noexcept {
#if defined(MINIOS_HAS_POSIX)
    ReleasePhysicalPage(frame);
#else
    ReleaseKernelFrame(frame);
#endif
}

}  // namespace XOS::MiniOS::Detail
