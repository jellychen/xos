/**
 * @file thread.cc
 * @brief Handshake transitions and allocator slow paths.
 */

#include "thread.h"

#include <cstdlib>
#include <limits>
#include <utility>

namespace XOS::Memora {

/**
 * @brief Registers an initially empty stack of roots.
 * @param heap Shared ownership domain for every local.
 */
Thread::Thread(Heap& heap) noexcept : heap_(heap) {
#if MEMORA_SINGLE_THREAD
    if (heap_.running_) {
        std::abort();
    }
#else

    /*
     * Registration cannot cross a frozen root snapshot.
     */
    std::unique_lock lock(heap_.gate_);
    heap_.resumed_.wait(lock, [this] { return !heap_.stopping_; });

    /*
     * Two active contexts on one system thread would wait on each other at a pause.
     * A native callback is allowed to attach while the original context is frozen.
     */
    for (auto* context = heap_.threads_; context; context = context->next_) {
        if (context->owner_ == owner_ && context->state_ != State::FROZEN) {
            std::abort();
        }
    }
#endif
    next_          = heap_.threads_;
    heap_.threads_ = this;
    ++heap_.running_;
    state_ = State::ACTIVE;
}

/**
 * @brief Removes only an active context with no outstanding locals.
 */
Thread::~Thread() {
    CheckActive();
#if !MEMORA_SINGLE_THREAD
    if (tasks_) {
        std::abort();
    }
#endif
    if (roots_.next_ != &roots_ || ranges_.next_ != &ranges_) {
        std::abort();
    }

    /*
     * Flush before deregistration so termination cannot miss a deleted edge.
     */
    Detail::Guard lock(heap_.gate_);
#if !MEMORA_SINGLE_THREAD
    heap_.Flush(*this);
#endif
    heap_.stats_.recycled_ += recycled_;
    for (auto* page : cache_) {
        heap_.Release(page);
    }
    while (reserved_) {
        heap_.Release(reserve_[--reserved_]);
    }

    /*
     * Registration order is independent of thread exit order.
     */
    auto** link = &heap_.threads_;
    while (*link != this) {
        link = &(*link)->next_;
    }
    *link = next_;
    Deactivate();
}

/**
 * @brief Enters a nested native region without taking the registry lock twice.
 */
void Thread::EnterNative() noexcept {
#if !MEMORA_SINGLE_THREAD
    if (owner_ != std::this_thread::get_id()) {
        std::abort();
    }
#endif
    if (native_depth_ == std::numeric_limits<std::size_t>::max()) [[unlikely]] {
        std::abort();
    }
    if (native_depth_++ == 0) {
        Leave();
    }
}

/**
 * @brief Balances native entry on the owner thread and waits for an in-flight pause.
 */
void Thread::LeaveNative() noexcept {
#if !MEMORA_SINGLE_THREAD
    if (owner_ != std::this_thread::get_id()) {
        std::abort();
    }
#endif
    if (!native_depth_) [[unlikely]] {
        std::abort();
    }
    if (--native_depth_ == 0) {
        Enter();
    }
}

/**
 * @brief Publishes immutable roots without waiting for a pending handshake.
 */
void Thread::Leave() noexcept {
    CheckActive();

    /*
     * A native call counts as acknowledged for every pause until reentry.
     */
    Detail::Guard lock(heap_.gate_);
    Deactivate();
}

/**
 * @brief Hands off immutable roots. Only a pending pause needs a final acknowledgement.
 */
void Thread::Deactivate() noexcept {
    state_ = State::FROZEN;
    --heap_.running_;
#if !MEMORA_SINGLE_THREAD
    if (!heap_.running_ && heap_.stopping_.load(std::memory_order_relaxed)) {
        heap_.quiescent_.notify_one();
    }
#endif
}

/**
 * @brief Serializes the end of native execution with snapshot and termination.
 */
void Thread::Enter() noexcept {
#if !MEMORA_SINGLE_THREAD

    /*
     * Recheck the predicate for successive collections and spurious wakeups.
     */
    std::unique_lock lock(heap_.gate_);
    Resume(lock);
#else
    ++heap_.running_;
    state_ = State::ACTIVE;
#endif
}

#if !MEMORA_SINGLE_THREAD

/**
 * @brief Rechecks successive pauses under the registry gate before exposing mutable roots.
 * @param lock Owned registry lock released only while waiting.
 */
void Thread::Resume(std::unique_lock<Detail::Mutex>& lock) noexcept {
    heap_.resumed_.wait(lock, [this] { return !heap_.stopping_; });
    ++heap_.running_;
    state_ = State::ACTIVE;
}
#endif

/**
 * @brief Acknowledges a pause even if another pause immediately follows.
 */
void Thread::Park() noexcept {
#if !MEMORA_SINGLE_THREAD

    /*
     * Only the last acknowledgement needs to wake the coordinator. Keep both
     * transitions under one lock to avoid a convoy of redundant acquisitions.
     */
    std::unique_lock lock(heap_.gate_);
    Deactivate();
    Resume(lock);
#endif
}

/**
 * @brief Keeps the managed roots frozen throughout synchronous collection.
 */
void Thread::Collect() noexcept {
    CheckActive();
    heap_.Collect(*this);
}

/**
 * @brief Revokes a cache entry before any operation that can park the thread.
 * @param layout Requested homogeneous span type.
 * @return Ready page or null after one budget recovery attempt.
 */
Detail::Span* Thread::Refill(const Detail::Layout& layout) noexcept {
    /*
     * Keep the last successful layout in slot zero. A span with scattered
     * survivors needs one bitmap search per contiguous hole, never per object.
     */
    auto slot = victim_++ % cache_.size();
    for (std::size_t i = 0; i < cache_.size(); ++i) {
        /*
         * Reuse matching partial pages before evicting a different layout.
         */
        auto* candidate = cache_[i];
        if (candidate && candidate->layout_ == &layout && candidate->used_ < candidate->capacity_) {
            if (candidate->cursor_ == candidate->end_) {
                candidate->FindRun();
            }
            std::swap(cache_[0], cache_[i]);
            return candidate;
        }
        if (!candidate || candidate->used_ == candidate->capacity_) {
            slot = i;
        }
    }
    if (auto* previous = std::exchange(cache_[slot], nullptr)) {
        if (previous->used_ < previous->capacity_) {
            /*
             * A displaced partial page may immediately serve another allocator.
             */
            Detail::Guard lock(heap_.gate_);
            heap_.Release(previous);
        }
    }

    /*
     * A failed request may mean that recoverable garbage occupies the budget.
     */
#if MEMORA_SINGLE_THREAD
    if (heap_.growth_ >= heap_.trigger_) {
        /*
         * Use the same bounded empty-page cache as the background worker.
         */
        heap_.Collect(*this, false);
    }
#endif

    /*
     * A sweep revokes all unconsumed leases before reclassifying those pages.
     */
    auto* page = reserved_ && reserve_[reserved_ - 1]->layout_ == &layout
                     ? reserve_[--reserved_]
                     : heap_.Acquire(*this, layout);
    if (!page) {
        Collect();
        page = heap_.Acquire(*this, layout);
    }
    if (page && page->cursor_ == page->end_) {
        page->FindRun();
    }
    cache_[slot] = page;
    std::swap(cache_[0], cache_[slot]);
    return page;
}

}
