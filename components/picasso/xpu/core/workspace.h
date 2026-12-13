/**
 * @file workspace.h
 * @brief Reusable storage for one synchronous path sweep.
 */

#ifndef XOS_PICASSO_XPU_CORE_WORKSPACE_H
#define XOS_PICASSO_XPU_CORE_WORKSPACE_H

#include "../../geometry/boolean/contour-path-builder.h"

#include <algorithm>
#include <array>
#include <memory>
#include <type_traits>
#include <utility>

namespace XOS::Picasso::Xpu::Detail::Mesh {

/**
 * @brief Keep stable node addresses during a sweep and reuse pages across paths on one thread.
 * @details Every graph node is trivially destructible. Reset invalidates all borrowed pointers
 * after the writer has copied the final positions and coverage into its own stream.
 */
class Workspace final {
    /**
     * @brief Bytes reserved on first use, sized for small paths.
     */
    static constexpr std::size_t first_bytes_ = 32 * 1024;

    /**
     * @brief Bytes per additional reusable page for complex fills.
     */
    static constexpr std::size_t page_bytes_ = 128 * 1024;

    /**
     * @brief Lazily allocated pages capped at 672 KiB per participating thread.
     */
    std::array<std::unique_ptr<std::byte[]>, 6> pages_;

    /**
     * @brief Extra pages and oversized contour arrays released after the current path.
     */
    std::vector<std::unique_ptr<std::byte[]>> overflow_;

    /**
     * @brief Index of the next reusable page to activate.
     */
    std::size_t page_ = 0;

    /**
     * @brief First unused pointer-aligned byte of the active page.
     */
    std::byte* cursor_ = nullptr;

    /**
     * @brief Number of usable bytes after the cursor.
     */
    std::size_t remaining_ = 0;

    /**
     * @brief Select a new page without relocating any existing graph nodes.
     * @param bytes Minimum contiguous byte count.
     * @throws std::bad_alloc If the page or ownership list cannot grow.
     */
    void Grow(std::size_t bytes) {
        const auto capacity = page_ == 0 ? first_bytes_ : page_bytes_;
        if (page_ < pages_.size() && bytes <= capacity) {
            auto& page = pages_[page_++];
            if (!page) {
                page = std::make_unique_for_overwrite<std::byte[]>(capacity);
            }
            cursor_    = page.get();
            remaining_ = capacity;
        } else {
            remaining_ = std::max(bytes, page_bytes_);
            overflow_.push_back(std::make_unique_for_overwrite<std::byte[]>(remaining_));
            cursor_ = overflow_.back().get();
        }
    }

    /**
     * @brief Advance by a whole number of pointer slots, preserving alignment for every node.
     * @param bytes Requested size in bytes, divisible by pointer alignment.
     * @return Storage borrowed until reset.
     * @throws std::bad_alloc If a new page cannot be allocated.
     */
    std::byte* Allocate(std::size_t bytes) {
        if (remaining_ < bytes) {
            Grow(bytes);
        }
        auto* result = cursor_;
        cursor_ += bytes;
        remaining_ -= bytes;
        return result;
    }

public:

    /**
     * @brief Normalized verbs and binary32 controls for this path only.
     */
    Picasso::Detail::Boolean::ContourPathBuilder input_{
        Picasso::Detail::Boolean::ContourPathFillType::WINDING};

    /**
     * @brief Release exceptional allocations and rewind the sweep without clearing node bytes.
     */
    void Reset() noexcept {
        page_      = 0;
        cursor_    = nullptr;
        remaining_ = 0;
        if (!overflow_.empty()) {
            decltype(overflow_){}.swap(overflow_);
        }
        /*
         * Avoid retaining a large imported drawing on a long-lived render thread.
         */
        if (input_.verbs_.capacity() > 4096 || input_.pts_.capacity() > 8192) {
            decltype(input_.verbs_){}.swap(input_.verbs_);
            decltype(input_.pts_){}.swap(input_.pts_);
        }
    }

    /**
     * @brief Construct one graph node in traversal order without a per-node alignment check.
     * @param args Arguments forwarded to the node constructor.
     * @return Initialized node borrowed until reset.
     * @throws std::bad_alloc On page allocation failure.
     */
    template <class T, class... Args>
    T* Make(Args&&... args) {
        static_assert(std::is_trivially_destructible_v<T>);
        static_assert(alignof(T) <= std::max(alignof(void*), alignof(double)));
        constexpr auto kAlignment = std::max(alignof(void*), alignof(double));
        constexpr auto kStride    = (sizeof(T) + kAlignment - 1) / kAlignment * kAlignment;
        return new (Allocate(kStride)) T(std::forward<Args>(args)...);
    }

    /**
     * @brief Construct an array of contour lists or event pointers in one allocation.
     * @param count Positive number of elements.
     * @return Contiguous storage borrowed until reset.
     * @throws std::bad_alloc If the byte count overflows or allocation fails.
     */
    template <class T>
    T* MakeArrayDefault(std::size_t count) {
        static_assert(std::is_trivially_destructible_v<T>);
        constexpr auto kAlignment = std::max(alignof(void*), alignof(double));
        static_assert(alignof(T) <= kAlignment);
        if (count > (SIZE_MAX - kAlignment + 1) / sizeof(T)) {
            throw std::bad_alloc();
        }
        const auto bytes = (count * sizeof(T) + kAlignment - 1) / kAlignment * kAlignment;
        return new (Allocate(bytes)) T[count];
    }
};

}

#endif
