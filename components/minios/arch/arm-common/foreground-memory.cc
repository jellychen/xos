/**
 * @file foreground-memory.cc
 * @brief Short-descriptor mappings for ARMv6 and ARMv7 foreground programs.
 */

#include "arch/foreground.h"
#if defined(MINIOS_COMPACT_ARM)
#include "arch/armv6/adaptive-pages.h"
#endif
#if defined(MINIOS_FOREGROUND_SMP)
#include "arch/arm-common/foreground-smp.h"
#endif

namespace XOS::MiniOS::Detail {

namespace {

/*
 * TTBR0 holds one domain with direct kernel mappings and one L2 table for user pages.
 */
alignas(16384) constinit uint32_t g_l1[4096]{};
alignas(1024) constinit uint32_t g_l2[256]{};
constinit bool      g_initialized = false;
constexpr uintptr_t kSectionSize  = 1u << 20;

/*
 * Domain 0, AP[1:0] = 01 for privileged RW. TEX=001 gives normal noncacheable RAM.
 */
#if defined(MINIOS_FOREGROUND_SMP)
constexpr uint32_t kShared = 1;
#else
constexpr uint32_t kShared = 0;
#endif
constexpr uint32_t kKernelSection = 0x1402 | (kShared << 16);

/*
 * Device, shared, privileged-only and execute-never.
 */
constexpr uint32_t kDeviceSection = 0x10416;

/**
 * @brief Orders prior page-table writes and retires stale translation entries.
 */
void FlushTlb() noexcept {
#if __ARM_ARCH >= 7
    asm volatile("dsb sy; mcr p15, 0, %0, c8, c7, 0; dsb sy; isb" : : "r"(0u) : "memory");
#else
    asm volatile("mcr p15, 0, %0, c7, c10, 4; mcr p15, 0, %0, c8, c7, 0; mcr p15, 0, %0, c7, c5, 4"
                 :
                 : "r"(0u)
                 : "memory");
#endif
}

/**
 * @brief Adds a privileged direct mapping of a single board section.
 * @param base Aligned physical and virtual base.
 * @param flags Kernel section attributes.
 */
void MapSection(uintptr_t base, uint32_t flags) noexcept {
    g_l1[base / kSectionSize] = base | flags;
}

}  // namespace

/**
 * @brief Install the common identity and user mappings on the calling CPU.
 */
void ActivateForegroundTables() noexcept {
    asm volatile("mcr p15, 0, %0, c2, c0, 2; mcr p15, 0, %1, c2, c0, 0; mcr p15, 0, %2, c3, c0, 0"
                 :
                 : "r"(0u), "r"(g_l1), "r"(1u)
                 : "memory");
    FlushTlb();

    uint32_t control;
    asm volatile("mrc p15, 0, %0, c1, c0, 0" : "=r"(control));

    /*
     * Extended short descriptors, using AP rather than access flags or TEX remapping.
     */
    control = (control & ~((1u << 29) | (1u << 28))) | (1u << 23) | 1u;
    asm volatile("mcr p15, 0, %0, c1, c0, 0" : : "r"(control) : "memory");
    FlushTlb();
}

/**
 * @brief Activates translation, retaining the kernel and the board's UART/IRQ registers.
 * @return True when the required translation tables have been installed.
 */
bool InitializeForeground() noexcept {
    if (g_initialized) {
        return true;
    }
#if defined(MINIOS_ARM_VERSATILE)
#if defined(MINIOS_COMPACT_ARM)
    for (uintptr_t base = 0; base < AdaptiveRamEnd(); base += kSectionSize) {
        if (base != kForegroundBase) {
            MapSection(base, kKernelSection);
        }
    }
#else
    MapSection(0x00000000, kKernelSection);
#endif
    MapSection(0x10100000, kDeviceSection);
#else
    MapSection(0x40200000, kKernelSection);
    MapSection(0x08000000, kDeviceSection);
    MapSection(0x09000000, kDeviceSection);
#endif
    g_l1[kForegroundBase / kSectionSize] = reinterpret_cast<uintptr_t>(g_l2) | 1;

    ActivateForegroundTables();
#if defined(MINIOS_FOREGROUND_SMP)
    StartForegroundCpus();
#endif
    g_initialized = true;
    return true;
}

/**
 * @brief Installs an AP/XN-protected small page or removes its translation.
 * @param page Index of the foreground page.
 * @param backing Kernel alias whose address is also the physical address.
 * @param writable True for a writable data page.
 * @param executable True for executable code.
 */
void SetForegroundPage(unsigned page, uintptr_t backing, bool writable, bool executable) noexcept {
    constexpr uint32_t normalUserPage = (kShared << 10) | (1u << 6) | (3u << 4) | 2u;
    g_l2[page] = backing == 0 ? 0
                              : backing | normalUserPage | (writable ? 0u : 1u << 9) |
                                    (executable ? 0u : 1u);
    FlushTlb();
#if defined(MINIOS_FOREGROUND_SMP)
    InvalidateForegroundSlices();
#endif
}

/**
 * @brief Invalidates instruction cache entries from the preceding user image.
 */
void SynchronizeForegroundCode() noexcept {
#if __ARM_ARCH >= 7
    asm volatile("dsb sy; mcr p15, 0, %0, c7, c5, 0; dsb sy; isb" : : "r"(0u) : "memory");
#else
    asm volatile("mcr p15, 0, %0, c7, c10, 4; mcr p15, 0, %0, c7, c5, 0; mcr p15, 0, %0, c7, c5, 4"
                 :
                 : "r"(0u)
                 : "memory");
#endif
}

}  // namespace XOS::MiniOS::Detail
