/**
 * @file marker.cc
 * @brief Page-local tracing and weak liveness checks.
 */

#include "marker.h"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <new>

namespace XOS::Memora::Detail {

/**
 * @brief Adds the unmarked positions of one rooted word under exclusive snapshot ownership.
 * @param page Snapshot page containing the rooted slots.
 * @param word Index of the mark word.
 * @param mask Positions supplied by the roots in this group.
 */
void Marker::ShadeWord(Span& page, std::size_t word, std::uint64_t mask) noexcept {
    /*
     * An overlapping batch or persistent root must never enqueue a second scan.
     */
    const auto previous = page.marked_[word].load(std::memory_order_relaxed);
    const auto fresh    = mask & ~previous;
    if (fresh) {
        page.marked_[word].store(previous | mask, std::memory_order_relaxed);
        if (page.layout_->scan_) {
            Schedule(page, word, fresh);
        }
    }
}

/**
 * @brief Combines a run of handles in the same bitmap word, preserving holes and aliases.
 * @param head Frozen list of nonempty thread-local roots.
 */
void Marker::ShadeRoots(const Root& head) noexcept {
    /*
     * Consecutive allocations often appear together in the intrusive root list.
     */
    auto* root = head.next_;
    while (root != &head) {
        /*
         * Use the page identity first. No integer pointer ordering is required.
         */
        auto&      page  = *root->cell_->span_;
        auto       index = page.Index(root->cell_);
        const auto word  = index / 64;
        auto       mask  = std::uint64_t{1} << (index % 64);
        root             = root->next_;
        while (root != &head && root->cell_->span_ == &page) {
            index = page.Index(root->cell_);
            if (index / 64 != word) {
                break;
            }
            mask |= std::uint64_t{1} << (index % 64);
            root = root->next_;
        }
        ShadeWord(page, word, mask);
    }
}

/**
 * @brief Marks contiguous root slots by word and queues only previously unseen objects.
 * @param run Exact interval retained by a live batch.
 */
void Marker::ShadeRun(const RootRun& run) noexcept {
    /*
     * Preserve independent roots in both boundary words, even when they coincide.
     */
    auto&          page  = *run.page_;
    const auto     first = run.first_ / 64;
    const auto     last  = (run.end_ - 1) / 64;
    constexpr auto kAll  = ~std::uint64_t{0};
    const auto     lower = kAll << (run.first_ % 64);
    const auto     upper = kAll >> (63 - (run.end_ - 1) % 64);
    for (auto word = first; word <= last; ++word) {
        /*
         * Root lists are frozen and no concurrent visitor has started yet.
         */
        const auto mask = (word == first ? lower : kAll) & (word == last ? upper : kAll);
        ShadeWord(page, word, mask);
    }
}

/**
 * @brief Estimates outstanding edge loads from at most 64 pages, discounting holes and stale slots.
 * @return True when the projected queue has at least 8192 edges to scan.
 */
bool Marker::HasParallelWork() const noexcept {
    /*
     * Extrapolate from a bounded prefix. Stop early on dense or wide pages.
     */
    constexpr std::size_t kSamplePages = 64;
    constexpr std::size_t kMinEdges    = 8192;
    const auto            sample       = std::min(pages_, kSamplePages);
    if (!sample) {
        return false;
    }
    auto  remaining = 1 + (kMinEdges * sample - 1) / pages_;
    auto* page      = head_;
    for (std::size_t i = 0; i < sample; ++i, page = page->work_) {
        /*
         * Every queue entry owns at least one dirty word. Only fresh bits need scans.
         */
        for (auto words = page->dirty_; words; words &= words - 1) {
            const auto count = std::popcount(page->pending_[std::countr_zero(words)]);
            const auto edges = count * page->layout_->edges_;
            if (edges >= remaining) {
                return true;
            }
            remaining -= edges;
        }
    }
    return false;
}

/**
 * @brief Claims a dense group and allows new discoveries to requeue its page.
 * @return Detached scan block or an empty block.
 */
MarkBlock Marker::Claim() noexcept {
    if (!head_) {
        return {};
    }

    /*
     * Remove the block before scanning so back edges can refill it safely.
     */
    auto&      span     = *head_;
    const auto word     = std::countr_zero(span.dirty_);
    auto       bits     = span.pending_[word];
    span.pending_[word] = 0;
    span.dirty_ &= span.dirty_ - 1;
    if (!span.dirty_) {
        head_ = span.work_;
        --pages_;
    }

    return {&span, static_cast<std::size_t>(word), bits};
}

/**
 * @brief Scans one group while the caller retains exclusive queue ownership.
 * @return False if no further work was available.
 */
bool Marker::Step() noexcept {
    /*
     * The shared visitor can reschedule the same span during this scan.
     */
    const auto block = Claim();
    if (!block.page_) {
        return false;
    }
    block.Scan(*this, block.page_->layout_->scan_);
    return true;
}

/**
 * @brief Reads final mark bits before the sweeper can reuse any slot.
 * @param cell Weak target under the registry lock.
 * @return True if the referent remains accessible.
 */
bool Marker::IsLive(Cell* cell) noexcept {
    if (!cell || !cell->span_->snapshot_) {
        return cell != nullptr;
    }

    /*
     * Locate the bit in the frozen allocation epoch.
     */
    const auto index = cell->span_->Index(cell);
    return (cell->span_->marked_[index / 64].load(std::memory_order_relaxed) >> (index % 64)) & 1;
}

}
