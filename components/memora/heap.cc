/**
 * @file heap.cc
 * @brief Shared allocator, pacing and snapshot-at-the-beginning collection.
 */

#include "heap.h"

#include "thread.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdlib>
#include <limits>
#include <memory>
#include <utility>

namespace XOS::Memora {

/**
 * @brief Initializes the soft growth window independently of the hard limit.
 * @param minimumBytes Minimum growth window in bytes.
 * @param limitBytes Maximum span footprint or zero.
 * @param markWorkers Desired total marker count, ignored on single-thread hosts.
 * @throws std::system_error if worker creation fails.
 */
Heap::Heap(std::size_t minimumBytes, std::size_t limitBytes, std::size_t markWorkers)
    : minimum_(std::max<std::size_t>(1, minimumBytes)),
      limit_(limitBytes ? limitBytes : std::numeric_limits<std::size_t>::max()),
      trigger_(std::min(minimum_, limit_))
#if !MEMORA_SINGLE_THREAD
      ,
      team_(marker_, trace_, markWorkers)
#endif
{
#if MEMORA_SINGLE_THREAD
    (void)markWorkers;
#endif
    stats_.goal_bytes_ = trigger_;
#if !MEMORA_SINGLE_THREAD
    worker_ = std::thread(&Heap::Run, this);
#endif
}

/**
 * @brief Initializes the default heap once, including when threads race on first use.
 * @return Runtime-owned shared heap.
 * @throws std::system_error if worker creation fails.
 */
Heap& Heap::Default() {
    /*
     * A function-local static avoids creating a worker for explicit-only users.
     */
    static Heap heap;
    return heap;
}

/**
 * @brief Rejects escaped users and joins tracing before releasing storage.
 */
Heap::~Heap() {
    {
        /*
         * No handle may later attempt to unregister from this heap.
         */
        Detail::Guard lock(gate_);
        if (threads_ || strong_.next_ != &strong_ || weak_.next_ != &weak_) {
            std::abort();
        }
#if !MEMORA_SINGLE_THREAD
        shutdown_ = true;
        work_ready_.notify_one();
#endif
    }
#if !MEMORA_SINGLE_THREAD
    worker_.join();
#endif
    while (pages_) {
        delete std::exchange(pages_, pages_->next_);
    }
}

/**
 * @brief Copies counters without exposing internal locks.
 * @return Most recent published measurements.
 */
Statistics Heap::Stats() const noexcept {
    /*
     * Account for pages that may still be owned by the concurrent sweeper.
     */
    Detail::Guard lock(gate_);
    return stats_;
}

/**
 * @brief Queues work without joining the collector or changing the caller's attachment.
 */
void Heap::RequestCollection() noexcept {
    /*
     * Repeated requests before the next snapshot share the same collection.
     */
    Detail::Guard lock(gate_);
    trim_ = true;
#if MEMORA_SINGLE_THREAD
    requested_ = true;
#else
    Schedule();
#endif
}

/**
 * @brief Publishes only partial pages to the reusable list.
 * @param span Exclusive page released under the gate, or null.
 */
void Heap::Release(Detail::Span* span) noexcept {
    if (span && span->used_ < span->capacity_) {
        span->ready_ = ready_;
        ready_       = span;
    }
}

/**
 * @brief Checks partial pages before charging fresh storage.
 * @param thread Requesting mutator whose roots stay visible during throttling.
 * @param layout Required size and scanner.
 * @return Page leased until the next handshake, or null on exhaustion.
 */
Detail::Span* Heap::Acquire(Thread& thread, const Detail::Layout& layout) noexcept {
    /*
     * A page request, rather than each allocation, crosses the shared gate.
     */
#if !MEMORA_SINGLE_THREAD
    std::unique_lock lock(gate_);

    /*
     * Bound concurrent allocation to a quarter window before yielding to the worker.
     * The remaining space accommodates survivors until sweep returns their holes.
     */
    const auto allowance = started_ != stats_.cycles_ ? trigger_ / 4 : trigger_;
    if (growth_ >= allowance && (requested_ || started_ != stats_.cycles_)) {
        /*
         * Limit black allocation while a slow marker or delayed worker catches up.
         * This thread owns no borrowed page across the wait and cannot delay a pause.
         */
        const auto previous = stats_.cycles_;
        thread.Deactivate();
        completed_.wait(lock, [this, previous] { return previous != stats_.cycles_; });
        thread.Resume(lock);
    }
#endif

    /*
     * Search only pages not currently leased to an allocator.
     */
    thread.allocating_ = true;
    auto** link        = &ready_;
    while (*link) {
        if ((*link)->layout_ == &layout) {
            /*
             * A cached empty page starts a new lifetime just like fresh storage.
             */
            auto* reused = std::exchange(*link, (*link)->ready_);
            if (reused->cached_) {
                reused->cached_ = false;
                stats_.cached_bytes_ -= reused->Bytes();
                ++stats_.reused_pages_;
                Charge(reused->Bytes());

                /*
                 * Lease adjacent empty pages under the same lock. Never skip a partial page
                 * or exceed the remaining window just to fill a private reserve.
                 */
                while (!layout.scan_ && *link && (*link)->cached_ && (*link)->layout_ == &layout &&
                       thread.reserved_ < thread.reserve_.size() &&
                       (!thread.reserved_ || thread.reserve_[0]->layout_ == &layout) &&
                       growth_ < trigger_ && reused->Bytes() <= trigger_ - growth_) {
                    /*
                     * Debit the shared cache before publishing the private lease.
                     */
                    auto* spare    = std::exchange(*link, (*link)->ready_);
                    spare->cached_ = false;
                    stats_.cached_bytes_ -= spare->Bytes();
                    ++stats_.reused_pages_;
                    Charge(spare->Bytes());
                    thread.reserve_[thread.reserved_++] = spare;
                }
            }
            return reused;
        }
        link = &(*link)->ready_;
    }

    /*
     * Check subtraction before allocation so the limit cannot wrap.
     */
    const auto available = limit_ - stats_.reserved_bytes_;
    if (available < sizeof(Detail::Span) ||
        Detail::Span::Capacity(layout) > (available - sizeof(Detail::Span)) / layout.stride_) {
        return nullptr;
    }

    /*
     * The ownership chain also covers pages leased to private caches.
     */
    auto* page = new (std::nothrow) Detail::Span(layout);
    if (!page || !page->storage_) {
        delete page;
        return nullptr;
    }
    page->next_ = pages_;
    pages_      = page;
    stats_.reserved_bytes_ += page->Bytes();
    stats_.peak_bytes_ = std::max(stats_.peak_bytes_, stats_.reserved_bytes_);
    Charge(page->Bytes());
    return page;
}

/**
 * @brief Applies the same pacing to fresh pages and recycled pages.
 * @param bytes Newly committed bytes in the current window.
 */
void Heap::Charge(std::size_t bytes) noexcept {
    growth_ += bytes;
#if !MEMORA_SINGLE_THREAD
    if (growth_ >= trigger_ && started_ == stats_.cycles_) {
        Schedule();
    }
#endif
}

#if !MEMORA_SINGLE_THREAD

/**
 * @brief Wakes an idle coordinator only for the first request of the next epoch.
 */
void Heap::Schedule() noexcept {
    if (!requested_) {
        requested_ = true;
        if (started_ == stats_.cycles_) {
            work_ready_.notify_one();
        }
    }
}

/**
 * @brief Publishes the epoch before releasing the gate so no second collector can overlap it.
 * @param lock Registry lock shared by the calling participant and the coordinator.
 */
void Heap::RunCycle(std::unique_lock<Detail::Mutex>& lock) noexcept {
    requested_ = false;
    ++started_;

    /*
     * A manual request takes priority over automatic empty-page reuse.
     */
    const bool recycle = !std::exchange(trim_, false);
    lock.unlock();
    Cycle(recycle);
    lock.lock();
    ++stats_.cycles_;
    completed_.notify_all();
}

/**
 * @brief Rechecks ownership after any synchronous caller has consumed a pending request.
 */
void Heap::Run() noexcept {
    /*
     * Release the gate while scanning so mutators can keep allocating.
     */
    std::unique_lock lock(gate_);
    for (;;) {
        work_ready_.wait(
            lock, [this] { return shutdown_ || (requested_ && started_ == stats_.cycles_); });
        if (shutdown_) {
            return;
        }
        RunCycle(lock);
    }
}
#endif

/**
 * @brief Requests a new cycle even if an older snapshot is already being traced.
 * @param thread Active participant requesting synchronous collection.
 * @param trim Release empty spans unless this is an automatic pressure cycle.
 */
void Heap::Collect(Thread& thread, bool trim) noexcept {
#if MEMORA_SINGLE_THREAD

    /*
     * A pending manual request takes priority over automatic recycling.
     */
    thread.Deactivate();
    const bool manual = std::exchange(trim_, false);
    requested_        = false;
    Cycle(!trim && !manual);
    ++stats_.cycles_;
    thread.Enter();
#else

    /*
     * A queued snapshot cannot slip between freezing the caller and choosing its goal.
     */
    std::unique_lock lock(gate_);
    thread.Deactivate();
    trim_ = trim_ || trim;
    if (!running_ && started_ == stats_.cycles_) {
        /*
         * The caller has already frozen its roots. Avoid a round trip to a sleeping worker.
         */
        RunCycle(lock);
        if (requested_) {
            /*
             * A request made during an inline cycle still needs a later snapshot.
             */
            work_ready_.notify_one();
        }
    } else {
        /*
         * An in-flight trace may have captured its roots before the current request.
         */
        const auto goal = started_ + 1;
        Schedule();
        completed_.wait(lock, [this, goal] { return stats_.cycles_ >= goal; });
    }
    thread.Resume(lock);
#endif
}

#if !MEMORA_SINGLE_THREAD

/**
 * @brief Publishes all remembered edges and contributes a bounded scan block.
 * @param thread Log owner or parked participant.
 */
void Heap::Flush(Thread& thread) noexcept {
    if (!thread.logged_) {
        return;
    }

    /*
     * No allocation or poll may separate exchange from this visibility boundary.
     */
    Detail::Guard lock(trace_);
    for (std::size_t i = 0; i < thread.logged_; ++i) {
        marker_.Remember(thread.log_[i]);
    }
    thread.logged_ = 0;
    marker_.Assist();
}

#endif

/**
 * @brief Captures roots or drains hidden work while all managed access is frozen.
 * @param snapshot Ownership chain retained by the collector.
 * @param begin Selects the first of the two pauses.
 */
void Heap::Pause(Detail::Span*& snapshot, bool begin) noexcept {
    /*
     * Include handshake latency in the observable pause budget.
     */
    const auto start = std::chrono::steady_clock::now();
#if !MEMORA_SINGLE_THREAD
    std::unique_lock lock(gate_);
    stopping_.store(true, std::memory_order_release);
    quiescent_.wait(lock, [this] { return running_ == 0; });
#endif
    if (begin) {
        /*
         * Isolate old pages. All subsequent allocations are implicitly black.
         */
        marking_             = true;
        snapshot             = std::exchange(pages_, nullptr);
        ready_               = nullptr;
        growth_              = 0;
        stats_.cached_bytes_ = 0;
        for (auto* page = snapshot; page; page = page->next_) {
            page->snapshot_ = true;
        }

        /*
         * Frozen native contexts participate without returning from foreign code.
         */
        std::size_t allocators = 0;
        for (auto* thread = threads_; thread; thread = thread->next_) {
            allocators += std::exchange(thread->allocating_, false);
            thread->cache_.fill(nullptr);
            thread->reserved_ = 0;
            stats_.recycled_ += std::exchange(thread->recycled_, 0);
            marker_.ShadeRoots(thread->roots_);

            /*
             * Cleared slots may hold stale bits. Trace exactly the published prefix.
             */
            for (auto* range = thread->ranges_.next_; range != &thread->ranges_;
                 range       = range->next_) {
                /*
                 * An inactive interval is not a root. Revoke it before any sweep can
                 * free its storage or offer it to an unrelated allocation.
                 */
                range->saved_runs_ = 0;
                for (std::size_t i = 0; i < range->run_count_; ++i) {
                    marker_.ShadeRun(range->runs_[i]);
                }
                for (std::size_t i = range->covered_; i < range->size_; ++i) {
                    marker_.Shade(range->cells_[i]);
                }
            }
        }
        for (auto* root = strong_.next_; root != &strong_; root = root->next_) {
            marker_.Shade(root->cell_);
        }

        /*
         * Scale up only for active allocators, keeping explicit small heaps and
         * finite budgets on their configured window. Ignore idle attachments.
         */
        constexpr std::size_t kMib = 1024 * 1024;
        parallel_window_           = minimum_;
        if (minimum_ >= 4 * kMib && limit_ == std::numeric_limits<std::size_t>::max()) {
            parallel_window_ =
                std::max(minimum_, std::min<std::size_t>(allocators, 8) * (2 * kMib));
        }
    }

    /*
     * Empty and leaf-only root sets have no transitive work. Complete weak clearing
     * before resuming so no writer or promotion can appear between phases.
     */
    if (!begin || !marker_.HasWork()) {
#if !MEMORA_SINGLE_THREAD

        /*
         * No producer remains between exchange and log publication.
         */
        for (auto* thread = threads_; thread; thread = thread->next_) {
            Flush(*thread);
        }
#endif
        while (marker_.Step()) {
            /*
             * A newly discovered edge can refill the page just drained.
             */
        }
        for (auto* root = weak_.next_; root != &weak_; root = root->next_) {
            if (!Detail::Marker::IsLive(root->cell_)) {
                root->cell_ = nullptr;
            }
        }
        marking_ = false;
    }

    /*
     * Publish the completed phase before admitting any managed operations.
     */
    const auto elapsed = std::chrono::steady_clock::now() - start;
    const auto ns      = std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count();
    ++stats_.pauses_;
    if (ns >= 1000000) {
        ++stats_.long_pauses_;
    }
    stats_.max_pause_ns_ = std::max<std::uint64_t>(stats_.max_pause_ns_, ns);
#if !MEMORA_SINGLE_THREAD
    stopping_.store(false, std::memory_order_release);
    resumed_.notify_all();
#endif
}

/**
 * @brief Replaces allocation maps with completed mark maps off the pause path.
 * @param snapshot Exclusive list of pre-snapshot spans.
 * @param recycle Allows bounded reuse for automatic cycles on unbounded heaps.
 */
void Heap::Sweep(Detail::Span* snapshot, bool recycle) noexcept {
    /*
     * A single growth window avoids host allocator churn. Do not pin storage on
     * budgeted heaps where an unrelated allocation could require these bytes.
     */
    constexpr std::size_t kCacheLimit = 16 * 1024 * 1024;
    const auto            budget      = recycle && limit_ == std::numeric_limits<std::size_t>::max()
                                            ? std::min(kCacheLimit, parallel_window_)
                                            : 0;
    std::size_t           cached      = 0;

    /*
     * Assemble a private list to amortize registry locking during reclamation.
     */
    Detail::Span* kept      = nullptr;
    std::size_t   freed     = 0;
    std::size_t   live      = 0;
    std::size_t   reclaimed = 0;
    std::size_t   liveBytes = 0;
    while (snapshot) {
        /*
         * Stop touching a page before making its slots available again.
         */
        auto*      page     = std::exchange(snapshot, snapshot->next_);
        const auto previous = page->used_;
        page->used_         = 0;
        for (std::size_t word = 0; word * 64 < page->capacity_; ++word) {
            page->allocated_[word] = page->marked_[word].load(std::memory_order_relaxed);
            if (page->allocated_[word]) {
                page->marked_[word].store(0, std::memory_order_relaxed);
            }
            page->used_ += std::popcount(page->allocated_[word]);
        }
        reclaimed += previous - page->used_;
        live += page->used_;
        liveBytes += page->used_ * page->layout_->stride_;
        if (!page->used_) {
            /*
             * Drop idle pages after one window and never cache dedicated large objects.
             */
            if (!previous || page->capacity_ == 1 || page->Bytes() > budget - cached) {
                freed += page->Bytes();
                delete page;
                continue;
            }
            page->cached_ = true;
            cached += page->Bytes();
        }
        page->snapshot_ = false;
        page->cursor_   = 0;
        page->end_      = page->cached_ ? page->capacity_ : 0;
        page->next_     = kept;
        kept            = page;
    }

    /*
     * Base the new growth window on live payload, accounting for the hard cap.
     */
    Detail::Guard lock(gate_);
    while (kept) {
        /*
         * Merge with pages allocated concurrently during tracing.
         */
        auto* page  = std::exchange(kept, kept->next_);
        page->next_ = pages_;
        pages_      = page;
        Release(page);
    }
    stats_.reserved_bytes_ -= freed;
    stats_.cached_bytes_ = cached;
    stats_.live_         = live;
    stats_.reclaimed_ += reclaimed;
#if !MEMORA_SINGLE_THREAD
    if (helper_blocks_) {
        ++stats_.parallel_cycles_;
        stats_.helper_blocks_ += std::exchange(helper_blocks_, 0);
    }
#endif

    /*
     * Exclude black allocations made during this cycle from the new baseline.
     */
    const auto base = stats_.reserved_bytes_ - growth_ - cached;

    /*
     * A two-live-set growth window amortizes large root scans. Saturate before doubling.
     */
    const auto room   = limit_ - base;
    const auto window = liveBytes > room / 2 ? room : liveBytes * 2;

    /*
     * A live set smaller than one ordinary page is cheap to trace even when many
     * senders compete for one slot. Avoid increasing memory for those heaps.
     */
    const auto floor   = liveBytes >= Detail::Span::target_bytes_ ? parallel_window_ : minimum_;
    trigger_           = std::min(room, std::max(floor, window));
    stats_.goal_bytes_ = base + trigger_;
}

/**
 * @brief Runs iterative tracing between short cooperative handshakes.
 * @param recycle True when empty spans can serve the next allocation window.
 */
void Heap::Cycle(bool recycle) noexcept {
    /*
     * Only this collector owns the snapshot chain until it is returned by Sweep.
     */
    Detail::Span* snapshot = nullptr;
    Pause(snapshot, true);
    if (!marking_) {
        Sweep(snapshot, recycle);
        return;
    }

    /*
     * Claim several page blocks per lock while retaining a bounded yield point.
     */
#if !MEMORA_SINGLE_THREAD
    std::size_t nextProbe = 0;
#endif
    bool pending = true;
    while (pending) {
#if !MEMORA_SINGLE_THREAD
        std::unique_lock lock(trace_);
        if (team_.Ready(nextProbe)) {
            lock.unlock();
            helper_blocks_ += team_.Trace();
            continue;
        }
#else
        Detail::Guard lock(trace_);
#endif
        for (int i = 0; i < 8 && pending; ++i) {
            pending = marker_.Step();
        }
    }
    Pause(snapshot, false);
    Sweep(snapshot, recycle);
}

}
