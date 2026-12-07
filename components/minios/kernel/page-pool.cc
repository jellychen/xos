/**
 * @file page-pool.cc
 * @brief Allocation and accounting for the kernel's reserved writable pages.
 */

#include "kernel/page-pool.h"

#include <stdint.h>

namespace XOS::MiniOS::Detail {
namespace {

// Data pages and their allocation bitmap. Only foreground kernel code modifies them.
constinit Page     g_pages[kPageCount]{};
constinit uint32_t g_allocated = 0;
static_assert(kPageCount <= 32);

}  // namespace

/**
 * @brief Claims the first free page and removes data left by its previous owner.
 * @return An owned, cleared page or null if the bitmap is full.
 */
Page* AllocatePage() noexcept {
    for (size_t index = 0; index < kPageCount; ++index) {
        // Each bit tracks one page; IRQ handlers never read or change this state.
        const uint32_t bit = 1u << index;
        if ((g_allocated & bit) == 0) {
            g_allocated |= bit;

            // Old file contents must disappear before the page is handed to a new owner.
            Page& page = g_pages[index];
            for (char& value : page.bytes_) {
                value = '\0';
            }
            return &page;
        }
    }
    return nullptr;
}

/**
 * @brief Clears the bitmap entry corresponding to a live page.
 * @param page Live page owned by the caller.
 */
void ReleasePage(Page& page) noexcept {
    // The pointer difference is defined because both pointers belong to g_pages.
    const size_t index = static_cast<size_t>(&page - g_pages);
    g_allocated &= ~(1u << index);
}

/**
 * @brief Counts unset allocation bits in the managed page range.
 * @return Number of available pages.
 */
size_t CountFreePages() noexcept {
    // Scan the small bitmap without needing a target-specific population count.
    size_t count = 0;
    for (size_t index = 0; index < kPageCount; ++index) {
        count += (g_allocated & (1u << index)) == 0;
    }
    return count;
}

}  // namespace XOS::MiniOS::Detail
