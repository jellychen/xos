/**
 * @file statistics.cc
 * @brief Serial kernel diagnostics, available even without a mounted system disk.
 */
#include "kernel/statistics.h"
#include "kernel/console.h"

#if defined(MINIOS_HAS_POSIX)
#include "arch/arm64/smp.h"
#endif

namespace XOS::MiniOS::Detail {
namespace {

/** @brief Reports the current and peak use and allocation failure count. */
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
    PrintWorkerStatistics();
#endif
}

}  // namespace XOS::MiniOS::Detail
