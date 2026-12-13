/**
 * @file span.h
 * @brief Bitmap-managed storage for a single object layout.
 */

#ifndef COMPONENTS_MEMORA_SPAN_H
#define COMPONENTS_MEMORA_SPAN_H

#include "layout.h"

#include <array>
#include <atomic>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <new>

namespace XOS::Memora::Detail {

/**
 * @brief One mutator owns allocation until the next snapshot hands the span to GC.
 */
struct Span {
    /**
     * @brief Limit mark metadata to 32 words even for very small values.
     */
    static constexpr std::size_t word_count_   = 32;
    static constexpr std::size_t target_bytes_ = 64 * 1024;

    /**
     * @brief Dense bits in increasing slot order.
     */
    using Bits = std::array<std::uint64_t, word_count_>;

    /**
     * @brief Permanent descriptor and raw storage with matching alignment.
     */
    const Layout* layout_;
    std::byte*    storage_;

    /**
     * @brief Valid slot count, search cursor and current occupied population.
     */
    std::size_t capacity_;
    std::size_t cursor_ = 0;
    std::size_t used_   = 0;

    /**
     * @brief Exclusive end of the current contiguous hole, initially the whole fresh page.
     */
    std::size_t end_ = capacity_;

    /**
     * @brief Prior survivors, reachability and outstanding scan bits for this cycle.
     */
    Bits                                                allocated_{};
    std::array<std::atomic<std::uint64_t>, word_count_> marked_{};
    Bits                                                pending_{};

    /**
     * @brief Nonempty pending word mask. A nonzero mask owns one queue entry.
     */
    std::uint32_t dirty_ = 0;

    /**
     * @brief False for new black spans allocated after the snapshot.
     */
    bool snapshot_ = false;

    /**
     * @brief An empty page retained for the next allocation window, charged once on lease.
     */
    bool cached_ = false;

    /**
     * @brief Independent ownership, allocation and mark work lists.
     */
    Span* next_  = nullptr;
    Span* ready_ = nullptr;
    Span* work_  = nullptr;

    /**
     * @brief Computes a bounded capacity, including dedicated large objects.
     * @param layout Permanent description of the payload.
     * @return Number of complete slots.
     */
    static std::size_t Capacity(const Layout& layout) noexcept {
        /*
         * Keep an oversized slot intact rather than slicing it across pages.
         */
        const auto count = target_bytes_ / layout.stride_;
        return count == 0 ? 1 : (count > word_count_ * 64 ? word_count_ * 64 : count);
    }

    /**
     * @brief Reserves a page. A null storage pointer reports allocation failure.
     * @param layout Permanent type descriptor.
     */
    explicit Span(const Layout& layout) noexcept
        : layout_(&layout),
          storage_(static_cast<std::byte*>(::operator new(
              Capacity(layout) * layout.stride_,
              std::align_val_t(layout.alignment_),
              std::nothrow))),
          capacity_(Capacity(layout)) {
    }

    /**
     * @brief Releases storage only after all slots have become unreachable.
     */
    ~Span() {
        ::operator delete(storage_, std::align_val_t(layout_->alignment_));
    }

    /**
     * @brief Forbids copying the storage owner.
     * @param other Original page.
     */
    Span(const Span& other) = delete;

    /**
     * @brief Preserves exclusive ownership.
     * @param other Original page.
     * @return Unavailable.
     */
    Span& operator=(const Span& other) = delete;

    /**
     * @brief Reports the page charge including side metadata.
     * @return Allocated bytes.
     */
    std::size_t Bytes() const noexcept {
        return sizeof(Span) + capacity_ * layout_->stride_;
    }

    /**
     * @brief Finds the next contiguous run of free slots in a partially occupied span.
     * @pre At least one slot remains and the previous run is exhausted.
     */
    void FindRun() noexcept {
        /*
         * Skip occupied bits and locate the start of the first hole.
         */
        while (cursor_ < capacity_) {
            /*
             * Only the suffix beginning at the uncommitted slot matters.
             */
            const auto occupied = allocated_[cursor_ / 64] >> (cursor_ % 64);
            if (!(occupied & 1)) {
                break;
            }
            cursor_ += std::countr_one(occupied);
        }

        /*
         * Coalesce empty words. Zero-fill from a shift is not part of this word.
         */
        end_ = cursor_;
        while (end_ < capacity_) {
            /*
             * The next survivor bounds the exclusive allocation range.
             */
            const auto occupied = allocated_[end_ / 64] >> (end_ % 64);
            if (occupied) {
                end_ += std::countr_zero(occupied);
                return;
            }
            end_ += 64 - end_ % 64;
        }
        end_ = capacity_;
    }

    /**
     * @brief Commits the last reservation after successful construction.
     */
    void Commit() noexcept {
        /*
         * The monotone cursor protects fresh slots. Only survivors need bitmap bits.
         */
        ++used_;
        ++cursor_;
    }

    /**
     * @brief Recovers the index of a live slot from this span.
     * @param cell Prefix of a live box in this page.
     * @return Zero-based slot number.
     */
    std::size_t Index(const Cell* cell) const noexcept {
#if MEMORA_EXPLICIT_INDEX
        return cell->index_;
#else
        return (reinterpret_cast<std::uintptr_t>(cell) -
                reinterpret_cast<std::uintptr_t>(storage_)) /
               layout_->stride_;
#endif
    }
};

}

#endif
