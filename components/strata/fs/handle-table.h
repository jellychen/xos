/**
 * @file handle-table.h
 * @brief Direct descriptor lookup with independently allocated and released pages.
 */

#ifndef STRATA_FS_HANDLE_TABLE_H
#define STRATA_FS_HANDLE_TABLE_H

#include "handle.h"

#include <span>
#include <utility>
#include <vector>

namespace XOS::Strata::Detail {

/**
 * @brief Keep live descriptions stable during growth and enumerate only open slots.
 * @details All access is serialized by the volume mutex. A copied table owns its
 * own paths and slots for atomic name changes and transaction rollback.
 */
class HandleTable {
public:

    /**
     * @brief Resolve a private descriptor without inserting a missing entry.
     * @param fd Descriptor supplied by the caller.
     * @return Live description, or null for an empty or unallocated slot.
     */
    [[nodiscard]] Handle* Find(int fd) noexcept {
        if (fd < 3) {
            return nullptr;
        }
        const auto index = static_cast<std::size_t>(fd - 3);
        const auto page  = index / width_;
        if (page >= pages_.size() || pages_[page].slots_.empty()) {
            return nullptr;
        }
        auto& handle = pages_[page].slots_[index % width_];
        return handle.path_.empty() ? nullptr : &handle;
    }

    /**
     * @brief Install an open description into a known vacant slot.
     * @param fd Valid unused number allocated by the volume.
     * @param handle Complete description with a nonempty canonical path.
     */
    void Insert(int fd, Handle&& handle) {
        const auto index = static_cast<std::size_t>(fd - 3);
        if (index / width_ >= pages_.size()) {
            pages_.resize(index / width_ + 1);
        }
        auto& page = pages_[index / width_];
        if (page.slots_.empty()) {
            page.slots_.resize(width_);
        }
        ++page.used_;
        handle.active_ = static_cast<std::uint32_t>(active_.size());
        active_.push_back(fd);
        page.slots_[index % width_] = std::move(handle);
    }

    /**
     * @brief Release one occupied slot after unlinking it from the name index.
     * @param fd Number of the description being closed.
     */
    void Erase(int fd) {
        const auto index  = static_cast<std::size_t>(fd - 3);
        auto&      page   = pages_[index / width_];
        auto&      handle = page.slots_[index % width_];
        if (fd != active_.back()) {
            const auto last         = active_.back();
            active_[handle.active_] = last;
            Find(last)->active_     = handle.active_;
        }
        active_.pop_back();
        handle = {};
        if (!--page.used_ && index >= width_) {
            std::vector<Handle>{}.swap(page.slots_);
        }
        /*
         * Retain the first page across ordinary open and close cycles.
         * Return large enumeration and directory allocations at quiescence.
         */
        if (active_.empty() && pages_.size() > 1) {
            pages_.resize(1);
            pages_.shrink_to_fit();
            std::vector<int>{}.swap(active_);
        }
    }

    /**
     * @brief List descriptors without scanning holes left by out-of-order closes.
     * @return Borrowed numbers valid until the next insertion or removal.
     */
    [[nodiscard]] std::span<const int> Active() const noexcept {
        return active_;
    }

private:

    /**
     * @brief Keep page allocations near four KiB on 64-bit builds.
     */
    static constexpr std::size_t width_ = 32;

    /**
     * @brief A sparse page can relinquish all its descriptions independently.
     */
    struct Page {
        /**
         * @brief All slots are empty until the first open in this page.
         */
        std::vector<Handle> slots_;

        /**
         * @brief Number of live descriptions preventing deallocation.
         */
        unsigned used_ = 0;
    };

    /**
     * @brief Direct directory indexed by descriptor number divided by page width.
     */
    std::vector<Page> pages_;

    /**
     * @brief Dense descriptor numbers for iteration and constant-time erase.
     */
    std::vector<int> active_;
};

}

#endif
