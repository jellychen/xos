/**
 * @file ring-area.h
 * @brief Page-indexed storage for one userspace ring mapping.
 */

#ifndef MINIOS_PROCESS_RING_AREA_H
#define MINIOS_PROCESS_RING_AREA_H

#include "arch/arm64/mmu.h"
#include "arch/arm64/physical-pages.h"
#include "kernel/frame-allocator.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Keeps single-page regions inline and larger frame indices outside user memory.
 */
class RingArea {
public:

    /**
     * @brief Maximum frame addresses stored in one index page.
     */
    static constexpr size_t kMaximumPages = kUserPage / sizeof(uintptr_t);

    /**
     * @brief Allocates zeroed pages. Release handles any partially initialized state.
     * @param bytes Required logical size.
     * @return True if the entire region is ready.
     */
    bool Allocate(size_t bytes) noexcept {
        if (!bytes || bytes > kMaximumPages * kUserPage) {
            return false;
        }

        const auto count = (bytes + kUserPage - 1) / kUserPage;
        if (count > 1) {
            const auto frame = ClaimKernelFrame();
            if (!frame) {
                return false;
            }
            index_ = new (reinterpret_cast<void*>(frame)) uintptr_t[kMaximumPages];
        }
        while (count_ < count) {
            const auto frame = ClaimPhysicalPage();
            if (!frame) {
                return false;
            }
            __builtin_memset(reinterpret_cast<void*>(frame), 0, kUserPage);
            (index_ ? index_ : &single_)[count_++] = frame;
        }
        return true;
    }

    /**
     * @brief Resolves a validated byte offset within a single frame.
     * @param offset Offset of a naturally aligned record that cannot cross a page boundary.
     * @return Kernel alias of the first byte.
     */
    uintptr_t At(size_t offset = 0) const noexcept {
        return (index_ ? index_[offset / kUserPage] : single_) + offset % kUserPage;
    }

    /**
     * @brief Reports the rounded mapping capacity.
     */
    size_t Size() const noexcept {
        return count_ * kUserPage;
    }

    /**
     * @brief Drops the ring's references. Userspace aliases have independent lifetimes.
     */
    void Release() noexcept {
        while (count_) {
            ReleasePhysicalPage(At(--count_ * kUserPage));
        }
        if (index_) {
            ReleaseKernelFrame(reinterpret_cast<uintptr_t>(index_));
        }
    }

private:

    /**
     * @brief Physical base used for a single-page area.
     */
    uintptr_t single_;

    /**
     * @brief Frame index allocated for multi-page areas.
     */
    uintptr_t* index_;

    /**
     * @brief Number of pages backing this mapping.
     */
    size_t count_;
};

}  // namespace XOS::MiniOS::Detail

#endif
