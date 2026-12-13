/**
 * @file page-pool.h
 * @brief Fixed, page-aligned memory reserved with the kernel image.
 */

#ifndef MINIOS_KERNEL_PAGE_POOL_H
#define MINIOS_KERNEL_PAGE_POOL_H

#include <stddef.h>

namespace XOS::MiniOS::Detail {

/*
 * Page bytes and the number of pages reserved for kernel-owned data.
 */
constexpr size_t kPageSize  = 4096;
constexpr size_t kPageCount = 16;

/**
 * @brief One writable page owned by the caller until it is returned to the pool.
 */
struct alignas(kPageSize) Page {
    /**
     * @brief Zero-filled data on allocation, with exactly kPageSize writable bytes.
     */
    char bytes_[kPageSize];
};

/**
 * @brief Claims and clears a page from the single-CPU pool.
 * @return Owned page, or null when every page is in use.
 */
[[nodiscard]] Page* AllocatePage() noexcept;

/**
 * @brief Returns a live page to the pool and ends all of its borrows.
 * @param page Live page previously returned by AllocatePage().
 */
void ReleasePage(Page& page) noexcept;

/**
 * @brief Counts pages that can currently be allocated.
 * @return Free page count, in the range zero through kPageCount.
 */
[[nodiscard]] size_t CountFreePages() noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
