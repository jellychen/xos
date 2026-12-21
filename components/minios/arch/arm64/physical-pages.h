/**
 * @file physical-pages.h
 * @brief Identity-mapped RAM available to the Arm virt kernel.
 */

#ifndef MINIOS_ARCH_ARM64_PHYSICAL_PAGES_H
#define MINIOS_ARCH_ARM64_PHYSICAL_PAGES_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Enables page allocation from the available boot RAM and small-image reserve.
 */
void InitializePhysicalPages() noexcept;

/**
 * @brief Registers a privileged GiB mapping during the boot table walk.
 * @param base Aligned address of the mapped block.
 * @param limit Exclusive physical allocation limit.
 */
void AddMappedBank(uintptr_t base, uintptr_t limit) noexcept;

/**
 * @brief Allocates a data frame from high memory first, preserving low boot and DMA space.
 * @return Directly addressable frame or zero when both pools are exhausted.
 */
[[nodiscard]] uintptr_t ClaimMappedPage() noexcept;

/**
 * @brief Reports the detected bank and current high page usage.
 */
void ReportPhysicalMemory() noexcept;

/**
 * @brief Returns the unallocated contiguous RAM available for scheduler tables.
 * @return Available bytes beyond the fixed boot reservations.
 */
[[nodiscard]] size_t AvailableBootRam() noexcept;

/**
 * @brief Reserves page-aligned, contiguous storage before the scheduler starts.
 * @param bytes Requested byte count, rounded up to pages.
 * @return Kernel pointer, or null when no contiguous span remains.
 */
[[nodiscard]] void* ReserveBootRam(size_t bytes) noexcept;

/**
 * @brief Claims a frame from free or unused RAM.
 * @return Physical address or zero on exhaustion. The contents are uninitialized.
 */
[[nodiscard]] uintptr_t ClaimPhysicalPage() noexcept;

/**
 * @brief Claims adjacent identity-mapped frames or leaves the pool intact on failure.
 */
[[nodiscard]] uintptr_t ClaimPhysicalRun(size_t count) noexcept;

/**
 * @brief Releases a whole ClaimPhysicalRun allocation that was never shared.
 */
void ReleasePhysicalRun(uintptr_t base, size_t count) noexcept;

/**
 * @brief Adds another owner of an allocated frame.
 * @param page Allocated physical frame address.
 */
void RetainPhysicalPage(uintptr_t page) noexcept;

/**
 * @brief Checks whether an allocated frame has more than one owner.
 * @param page Allocated physical frame address.
 * @return True when another owner still refers to the frame.
 */
[[nodiscard]] bool IsPhysicalPageShared(uintptr_t page) noexcept;

/**
 * @brief Optional callback when a shared frame returns to its sole cache owner.
 * @details CPU 0 serializes shared references and file cache detachment.
 */
inline constinit void (*g_exclusiveFrameHook)(uintptr_t) noexcept = nullptr;

/**
 * @brief Drops an owner after invalidating its hardware mapping and recycles the last reference.
 * @param page Owned physical frame address.
 */
void ReleasePhysicalPage(uintptr_t page) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
