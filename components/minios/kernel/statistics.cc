/**
 * @file statistics.cc
 * @brief Serial kernel diagnostics, available even without a mounted system disk.
 */

#include "kernel/statistics.h"

#include "kernel/console.h"

#if defined(MINIOS_HAS_POSIX)
#include "arch/arm64/clock.h"
#include "arch/arm64/mmu.h"
#include "arch/arm64/smp.h"
#endif

namespace XOS::MiniOS::Detail {

namespace {

/**
 * @brief Reports the current and peak use and allocation failure count.
 */
void Report(const char* name, const ResourceUsage& usage) noexcept {
    WriteText(name);
    WriteText(" live ");
    WriteNumber(usage.live_);
    WriteText(" peak ");
    WriteNumber(usage.peak_);
    WriteText(" failed ");
    WriteNumber(usage.failures_);
    WriteCharacter('\n');
}

}  // namespace

void PrintStatistics() noexcept {
    Report("kernel frames", g_kernelFrames);
    Report("descriptors", g_descriptorUsage);
#if defined(MINIOS_HAS_POSIX)
    WriteText("paging packed ");
    WriteNumber(g_paging.packed_);
    WriteText(" restored ");
    WriteNumber(g_paging.restored_);
    WriteText(" reclaimed ");
    WriteNumber(g_paging.pressure_);
    WriteText(" cross-process ");
    WriteNumber(g_paging.remote_);
    WriteText(" automatic ");
    WriteNumber(g_paging.automatic_);
    WriteText(" mean-ns ");
    const uint64_t ticks = g_paging.remote_ ? g_paging.remote_ticks_ / g_paging.remote_ : 0;
    WriteNumber(static_cast<uint32_t>(ticks * 1000000000ull / CounterInterval(1)));
    WriteCharacter('\n');
    PrintWorkerStatistics();
#endif
}

}  // namespace XOS::MiniOS::Detail
