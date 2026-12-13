/**
 * @file frame-allocator.h
 * @brief Stable page interface for kernel data structures across all boards.
 */

#ifndef MINIOS_KERNEL_FRAME_ALLOCATOR_H
#define MINIOS_KERNEL_FRAME_ALLOCATOR_H

#include "kernel/object-pool.h"
#include "kernel/page-pool.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Claims one aligned, kernel-accessible frame, or zero on exhaustion.
 */
[[nodiscard]] uintptr_t ClaimKernelFrame() noexcept;

/**
 * @brief Returns a frame previously obtained from ClaimKernelFrame.
 */
void ReleaseKernelFrame(uintptr_t frame) noexcept;

/**
 * @brief Non-moving kernel objects sharing frames from the selected board allocator.
 */
template <typename T>
using KernelObjectPool = ObjectPool<T, kPageSize, ClaimKernelFrame, ReleaseKernelFrame>;

}  // namespace XOS::MiniOS::Detail

#endif
