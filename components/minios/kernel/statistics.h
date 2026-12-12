/**
 * @file statistics.h
 * @brief Boot-lifetime resource counters maintained by the serialized kernel allocator.
 */
#ifndef MINIOS_KERNEL_STATISTICS_H
#define MINIOS_KERNEL_STATISTICS_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/** @brief Current use, high-water mark and cumulative failed allocations. */
struct ResourceUsage {
    uint32_t live_;
    uint32_t peak_;
    uint32_t failures_;

    /** @brief Records a successful acquisition. */
    void Add() noexcept {
        if (++live_ > peak_) {
            peak_ = live_;
        }
    }
};

/** @brief Storage pages dedicated to kernel objects and sparse descriptor tables. */
inline constinit ResourceUsage g_kernelFrames{};
/** @brief Live file descriptor slots across all processes, including aliases. */
inline constinit ResourceUsage g_descriptorUsage{};

/** @brief Writes a point-in-time resource summary to the kernel console. */
void PrintStatistics() noexcept;

}  // namespace XOS::MiniOS::Detail
#endif
