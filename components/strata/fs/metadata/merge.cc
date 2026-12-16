/**
 * @file merge.cc
 * @brief Stream ordered mutations into immutable trees with bounded working memory.
 */

#include "store.h"

#include "../container.h"
#include "../profile.h"

#include <algorithm>

namespace XOS::Strata::Detail::Metadata {

/**
 * @brief Preserve the highest live page as well as the current log when trimming.
 * @return Exclusive logical end in bytes.
 */
Number Root::Limit() const noexcept {
    Number result = end_;
    for (unsigned i = 0; i < count_; ++i) {
        result = std::max(result, runs_[i].End());
    }
    return result;
}

/**
 * @brief Choose the first page-aligned hole large enough for a complete journal.
 * @param floor Exclusive end of the protected metadata prefix, zero when absent.
 * @return First writable log position, checked against capacity before writing.
 */
Number Root::LogStart(Number floor) const noexcept {
    Number first = kPageBase +
                   (std::max<Number>(0, floor - kPageBase) + kPageSize - 1) / kPageSize * kPageSize;
    for (;;) {
        const auto previous = first;
        for (unsigned i = 0; i < count_; ++i) {
            const auto& run   = runs_[i];
            const auto  start = kPageBase + Number(run.first_) * kPageSize;
            if (start < first + kLogLimit && run.End() > first) {
                first = run.End();
            }
        }
        if (previous == first) {
            return first;
        }
    }
}

/**
 * @brief Keep an ordinary checkpoint from rewriting every older generation at once.
 * @param pages Estimated incoming memory tree size in pages.
 * @return Prefix length preserving the descriptor capacity and newest-first order.
 */
unsigned Root::MergeInputs(unsigned pages) const noexcept {
    /*
     * Leave space in the descriptor for the smaller levels still being
     * assembled. Scale the target for indexes larger than the usual
     * ten-million-file workload without changing the root format.
     */
    constexpr unsigned kTarget = (160U << 20) / kPageSize;
    Number             live    = 0;
    for (unsigned i = 0; i < count_; ++i) {
        live += runs_[i].pages_;
    }
    const auto limit = std::max<Number>(kTarget, live / 12);

    /*
     * At capacity the first run must be absorbed even if it is oversized.
     * Older tables remain referenced. Their tombstones are still required.
     */
    unsigned inputs = 0;
    while (inputs < count_) {
        const auto next = runs_[inputs].pages_;
        if ((inputs || count_ < kRuns) &&
            (next > pages + pages / 2 + 1 || Number(pages) + next > limit)) {
            break;
        }
        pages += next;
        ++inputs;
    }
    return inputs;
}

/**
 * @brief Merge a sorted prefix of disk tables with the latest in-memory mutations.
 * @param inputs Number of disk tables, ordered newest first.
 * @param result Receives the complete replacement.
 * @return Storage status.
 */
int Store::Merge(unsigned inputs, Run& result) {
    for (unsigned i = 0; i < inputs; ++i) {
        int status = pages_.Seek(active_.runs_[i], {}, 1, cursors_[i]);
        if (status != SQLITE_OK) {
            return status;
        }
    }
    auto* entry = tree_.Find({}, 1);
    for (;;) {
        /*
         * Ties resolve to the newest source. A tombstone may be omitted only
         * after the oldest table participates in the same atomic replacement.
         */
        View     key     = entry ? entry->Key() : View{};
        View     value   = entry ? entry->Value() : View{};
        bool     removed = entry && entry->removed_;
        unsigned source  = 0;
        for (unsigned i = 0; i < inputs; ++i) {
            const auto& cursor = cursors_[i];
            if (!cursor.Key().empty() && (key.empty() || cursor.Key() < key)) {
                source  = i + 1;
                key     = cursor.Key();
                value   = cursor.Value();
                removed = cursor.removed_;
            }
        }
        if (key.empty()) {
            return pages_.Finish(result);
        }
        if (!removed || inputs < active_.count_) {
            const auto status = pages_.Append(key, value, removed);
            if (status != SQLITE_OK) {
                return status;
            }
        }

        /*
         * Walk backwards so the row supplying the borrowed key advances last.
         */
        for (auto i = inputs; i > 0 && i >= source; --i) {
            auto& cursor = cursors_[i - 1];
            if (cursor.Key() == key) {
                const auto status = pages_.Advance(active_.runs_[i - 1], cursor);
                if (status != SQLITE_OK) {
                    return status;
                }
            }
        }
        if (!source) {
            entry = tree_.Find(key, 3);
        }
    }
}

/**
 * @brief Pick disjoint page ranges and fold only similarly sized recent trees.
 * @param all Force a full checkpoint for explicit space reclamation.
 * @return Storage status. The published descriptor is never overwritten here.
 */
int Store::Stage(bool all) {
    auto estimate = static_cast<unsigned>((tree_.bytes_ + kPageSize - 1) / kPageSize);
    auto inputs   = all ? active_.count_ : active_.MergeInputs(estimate);
    if (all && merge_pages_) {
        /*
         * Keep all older runs and their tombstones reachable. When the root
         * descriptor is full, absorbing one run is mandatory to publish safely.
         */
        Number remaining = merge_pages_;
        inputs           = 0;
        while (inputs < active_.count_ && active_.runs_[inputs].pages_ <= remaining) {
            remaining -= active_.runs_[inputs].pages_;
            ++inputs;
        }
        if (!inputs && active_.count_ == kRuns) {
            inputs = 1;
        }
    }
    for (unsigned i = 0; i < inputs; ++i) {
        estimate += active_.runs_[i].pages_;
    }

    /*
     * Before publication, both the previous durable trees and the latest
     * transaction spills are protected. Reuse an earlier hole when possible.
     */
    constexpr unsigned kLimit = static_cast<unsigned>((kIndexCapacity - kPageBase) / kPageSize);
    std::array<Run, 2 * kRuns + 2> live;
    unsigned                       count = 0;
    if (protected_end_ > kPageBase) {
        auto& prior  = live[count++];
        prior.first_ = 0;
        prior.pages_ =
            static_cast<unsigned>((protected_end_ - kPageBase + kPageSize - 1) / kPageSize);
    }
    if (root_.start_ < root_.end_) {
        auto& log  = live[count++];
        log.first_ = static_cast<unsigned>((root_.start_ - kPageBase) / kPageSize);
        log.pages_ = static_cast<unsigned>((root_.end_ - root_.start_ + kPageSize - 1) / kPageSize);
    }
    for (const auto* state : {&root_, &active_}) {
        for (unsigned i = 0; i < state->count_; ++i) {
            live[count++] = state->runs_[i];
        }
    }
    std::sort(live.begin(), live.begin() + count, [](const Run& left, const Run& right) {
        return left.first_ < right.first_;
    });
    unsigned tail = 0, first = 0, limit = kLimit;
    bool     found = false;
    for (unsigned i = 0; i < count; ++i) {
        const auto& range = live[i];
        if (!found && range.first_ >= tail && range.first_ - tail >= estimate) {
            first = tail;
            limit = range.first_;
            found = true;
        }
        tail = std::max(tail, range.first_ + range.pages_);
    }
#ifndef STRATA_NO_PERF
    const auto start = Timestamp();
#endif
    pages_.Begin(found ? first : tail, limit);
    Run output;
    int status = Merge(inputs, output);
    if (status == SQLITE_FULL && found) {
        /*
         * Long cells and separators can exceed the space estimate. Retry in
         * the unallocated suffix without exposing any of the partial output.
         */
        pages_.Begin(tail, kLimit);
        status = Merge(inputs, output);
    }
    if (status != SQLITE_OK) {
        return status;
    }

#ifndef STRATA_NO_PERF
    if (current_profile) {
        current_profile->merge_ += Timestamp() - start;
        current_profile->merge_inputs_ += inputs;
        current_profile->merge_pages_ += output.pages_;
    }
#endif

    /*
     * Undo after a spill replays the old bounded log. It must not depend on
     * the previous arena contents or on any tentative output pages.
     */
    Root replacement;
    replacement.sequence_ = active_.sequence_;
    if (output.pages_) {
        replacement.runs_[replacement.count_++] = output;
    }
    for (auto i = inputs; i < active_.count_; ++i) {
        replacement.runs_[replacement.count_++] = active_.runs_[i];
    }
    ResetCursors();
    active_ = replacement;
    staged_ = true;
    tree_.Clear();
    return SQLITE_OK;
}

}
