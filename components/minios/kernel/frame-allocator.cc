/**
 * @file frame-allocator.cc
 * @brief Frame providers for mapped physical RAM and reserved kernel pages.
 */

#include "kernel/frame-allocator.h"

#include "kernel/statistics.h"

#if defined(MINIOS_HAS_POSIX)
#include "arch/arm64/mmu.h"
#include "arch/arm64/physical-pages.h"
#endif

namespace XOS::MiniOS::Detail {

uintptr_t ClaimKernelFrame() noexcept {
#if defined(MINIOS_HAS_POSIX)
    static_assert(kUserPage == kPageSize);
    const uintptr_t frame = ClaimPhysicalPage();
#else
    const uintptr_t frame = reinterpret_cast<uintptr_t>(AllocatePage());
#endif
    if (frame) {
        g_kernelFrames.Add();
    } else {
        ++g_kernelFrames.failures_;
    }
    return frame;
}

void ReleaseKernelFrame(uintptr_t frame) noexcept {
    --g_kernelFrames.live_;
#if defined(MINIOS_HAS_POSIX)
    ReleasePhysicalPage(frame);
#else

    /*
     * Restore the original array element's lifetime before returning it to the page stack.
     */
    ReleasePage(*new (reinterpret_cast<void*>(frame)) Page);
#endif
}

}  // namespace XOS::MiniOS::Detail
