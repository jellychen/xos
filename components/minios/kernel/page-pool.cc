/**
 * @file page-pool.cc
 * @brief Allocation and accounting for the kernel's reserved writable pages.
 */

#include "kernel/page-pool.h"

#include "kernel/page-slots.h"

namespace XOS::MiniOS::Detail {

namespace {

/*
 * Reserved data pages and free slots. Only foreground kernel code modifies the pool.
 */
constinit Page                  g_pages[kPageCount]{};
constinit PageSlots<kPageCount> g_slots;

}  // namespace

/**
 * @brief Claims a free page and removes data left by its previous owner.
 * @return An owned, cleared page or null if no slot is available.
 */
Page* AllocatePage() noexcept {
    const size_t index = g_slots.Claim();
    if (index == kPageCount) {
        return nullptr;
    }
    Page& page = g_pages[index];
    for (char& value : page.bytes_) {
        value = '\0';
    }
    return &page;
}

/**
 * @brief Returns a live page's index to the free stack.
 * @param page Live page owned by the caller.
 */
void ReleasePage(Page& page) noexcept {
    /*
     * The pointer difference is defined because both pointers belong to g_pages.
     */
    const size_t index = static_cast<size_t>(&page - g_pages);
    g_slots.Release(index);
}

/**
 * @brief Returns the number of free slots.
 * @return Number of available pages.
 */
size_t CountFreePages() noexcept {
    return g_slots.Free();
}

}  // namespace XOS::MiniOS::Detail
