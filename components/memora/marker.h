/**
 * @file marker.h
 * @brief Allocation-free batched tracing over span bitmaps.
 */

#ifndef COMPONENTS_MEMORA_MARKER_H
#define COMPONENTS_MEMORA_MARKER_H

#include "root-run.h"
#include "root.h"
#include "span.h"

namespace XOS::Memora::Detail {

/**
 * @brief A single claim transfers exclusive scanning rights for up to 64 slots.
 */
struct MarkBlock {
    /**
     * @brief Immutable payload storage and exact slot subset.
     */
    Span*         page_;
    std::size_t   word_;
    std::uint64_t bits_;

    /**
     * @brief Walks a detached word using the scanner selected by the caller.
     * @param visitor Serial or worker-local tracer.
     * @param scan Type-specific field enumerator.
     */
    template <typename Visitor>
    void Scan(Visitor& visitor, void (*scan)(Visitor&, std::byte*) noexcept) const noexcept {
        /*
         * Only field loads touch mutable object data.
         */
        auto bits = bits_;
        while (bits) {
            /*
             * Keep the scan in ascending address order.
             */
            const auto index = word_ * 64 + std::countr_zero(bits);
            scan(visitor, page_->storage_ + index * page_->layout_->stride_);
            bits &= bits - 1;
        }
    }
};

/**
 * @brief Maintains the serialized page queue. Competing scans share only the discovery bitmap.
 */
class Marker {
public:

    /**
     * @brief Claims a target shared by independent workers and mutator assists.
     * @param cell Nullable target from any precise edge.
     * @return True when the caller owns the field scan.
     */
    static bool Discover(Cell* cell) noexcept {
        if (!cell || !cell->span_->snapshot_) {
            return false;
        }

        /*
         * Test first so popular already-black objects never bounce a cache line.
         */
        auto&      span  = *cell->span_;
        const auto index = span.Index(cell);
        const auto bit   = std::uint64_t{1} << (index % 64);
        auto&      word  = span.marked_[index / 64];
        return !(word.load(std::memory_order_relaxed) & bit) &&
               !(word.fetch_or(bit, std::memory_order_relaxed) & bit) && span.layout_->scan_;
    }

    /**
     * @brief Enqueues a uniquely claimed set of non-leaf positions under the queue lock.
     * @param span Page owning the positions.
     * @param word Index of the affected word.
     * @param bits Previously unclaimed positions.
     */
    void Schedule(Span& span, std::size_t word, std::uint64_t bits) noexcept {
        if (!span.dirty_) {
            span.work_ = head_;
            head_      = &span;
            ++pages_;
        }
        span.pending_[word] |= bits;
        span.dirty_ |= std::uint32_t{1} << word;
    }

    /**
     * @brief Transfers a worker's already marked target to the shared queue.
     * @param cell Unscanned non-leaf cell owned by the caller.
     */
    void Schedule(Cell* cell) noexcept {
        /*
         * Recover the exact slot from the stable header.
         */
        auto&      span  = *cell->span_;
        const auto index = span.Index(cell);
        Schedule(span, index / 64, std::uint64_t{1} << (index % 64));
    }

    /**
     * @brief Resolves a target once while the coordinator has exclusive ownership of marking.
     * @param cell Nullable root or field.
     */
    void Shade(Cell* cell) noexcept {
        if (!cell || !cell->span_->snapshot_) {
            return;
        }

        /*
         * The snapshot and serial visitor need no competing atomic update.
         */
        auto&      span     = *cell->span_;
        const auto index    = span.Index(cell);
        const auto word     = index / 64;
        const auto bit      = std::uint64_t{1} << (index % 64);
        const auto previous = span.marked_[word].load(std::memory_order_relaxed);
        if (previous & bit) {
            return;
        }
        span.marked_[word].store(previous | bit, std::memory_order_relaxed);
        if (span.layout_->scan_) {
            Schedule(span, word, bit);
        }
    }

    /**
     * @brief Receives a weak promotion or an overwritten edge under the queue lock.
     * @param cell Nullable referent.
     */
    void Remember(Cell* cell) noexcept {
        if (!parallel_) {
            Shade(cell);
        } else if (Discover(cell)) {
            Schedule(cell);
        }
    }

    /**
     * @brief Assists serial tracing without racing independent scanners.
     */
    void Assist() noexcept {
        if (!parallel_) {
            Step();
        }
    }

    /**
     * @brief Removes one queued word before a worker starts scanning it.
     * @return Detached block or a null page if the queue is empty.
     */
    [[nodiscard]] MarkBlock Claim() noexcept;

    /**
     * @brief Counts pages with pending scans only while holding the trace lock.
     * @return Estimated independent work at this instant.
     */
    [[nodiscard]] std::size_t QueuedPages() const noexcept {
        return pages_;
    }

    /**
     * @brief Samples pending masks under the queue lock without changing any claims.
     * @return True if the estimated number of reference loads justifies a parallel scan.
     */
    [[nodiscard]] bool HasParallelWork() const noexcept;

    /**
     * @brief Selects atomic discovery for mutator assists until all workers retire.
     * @param active Whether independent scanners can run outside the trace lock.
     */
    void SetParallel(bool active) noexcept {
        parallel_ = active;
    }

    /**
     * @brief Drains at most one 64-slot block before yielding the trace lock.
     * @return True if a block was processed.
     */
    bool Step() noexcept;

    /**
     * @brief Coalesces nearby local handles without assuming that all adjacent cells are live.
     * @param head Frozen sentinel on one attached thread.
     */
    void ShadeRoots(const Root& head) noexcept;

    /**
     * @brief Marks a precise run of consecutive objects under the snapshot gate.
     * @param run Consecutive live cells belonging to the same page.
     */
    void ShadeRun(const RootRun& run) noexcept;

    /**
     * @brief Inspects the queue while the collector has exclusive access.
     * @return True when at least one object with outgoing slots needs a scan.
     */
    [[nodiscard]] bool HasWork() const noexcept {
        return head_ != nullptr;
    }

    /**
     * @brief Tests whether a weak target survived the completed trace.
     * @param cell Nullable weak target.
     * @return True for black allocations and marked snapshot objects.
     */
    static bool IsLive(Cell* cell) noexcept;

private:

    /**
     * @brief Merges the exact live mask for one word during the initial snapshot.
     * @param page Snapshot page containing the rooted slots.
     * @param word Zero-based word number.
     * @param mask Rooted positions only, with possible duplicates from earlier roots.
     */
    void ShadeWord(Span& page, std::size_t word, std::uint64_t mask) noexcept;

    /**
     * @brief Stack of pages with at least one pending scan word.
     */
    Span* head_ = nullptr;

    /**
     * @brief Queued pages exclude wholly claimed and private work.
     */
    std::size_t pages_ = 0;

    /**
     * @brief Changes only while owning the shared queue.
     */
    bool parallel_ = false;
};

}

#endif
