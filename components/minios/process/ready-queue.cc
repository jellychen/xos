/**
 * @file ready-queue.cc
 * @brief Fixed-priority queues and an ordinary queue ordered by virtual runtime.
 */

#include "process/ready-queue.h"

#include "process/deadline-queue.h"
#include "process/futex.h"
#include "process/wait-queue.h"
#include "process/task.h"

namespace XOS::MiniOS::Detail {
namespace {

/**
 * @brief Intrusive ready list at one priority, with FIFO order for equal keys.
 */
struct ReadyQueue {
    /**
     * @brief Oldest and newest ready thread, null when empty.
     */
    Thread* first_;
    Thread* last_;
};

// CPU 0 owns both the queues and the two words marking nonempty priorities.
constinit ReadyQueue g_ready[Abi::kSchedMaximumPriority + 1]{};
constinit uint64_t   g_nonempty[(Abi::kSchedMaximumPriority + 64) / 64]{};

// New threads start at the shared virtual clock. Sleepers can retain a bounded lead.
constinit uint64_t g_fairClock  = 0;
constinit uint64_t g_wakeCredit = 0;

/**
 * @brief Finds the insertion predecessor for an ordinary thread, keeping equal keys FIFO.
 * @param queue Ordinary ready list.
 * @param runtime Virtual runtime of the inserting thread.
 * @return Predecessor or null for insertion at the head.
 */
Thread* FairPredecessor(const ReadyQueue& queue, uint64_t runtime) noexcept {
    if (queue.last_ == nullptr || runtime >= queue.last_->virtual_runtime_) {
        return queue.last_;
    }
    if (runtime < queue.first_->virtual_runtime_) {
        return nullptr;
    }

    // Wakes usually land near the head and expired slices near the tail.
    if (runtime - queue.first_->virtual_runtime_ < queue.last_->virtual_runtime_ - runtime) {
        Thread* previous = queue.first_;
        while (previous->ready_next_->virtual_runtime_ <= runtime) {
            previous = previous->ready_next_;
        }
        return previous;
    }
    Thread* previous = queue.last_->ready_previous_;
    while (previous->virtual_runtime_ > runtime) {
        previous = previous->ready_previous_;
    }
    return previous;
}

/**
 * @brief Finds the highest occupied priority below the supplied limit.
 * @param limit Exclusive upper bound on priority.
 * @return First thread in the highest eligible queue, or null when none is occupied.
 */
Thread* FindReadyBelow(unsigned limit) noexcept {
    while (limit != 0) {
        const unsigned last     = limit - 1;
        const unsigned word     = last / 64;
        const uint64_t mask     = UINT64_MAX >> (63 - last % 64);
        const uint64_t occupied = g_nonempty[word] & mask;
        if (occupied != 0) {
            return g_ready[word * 64 + 63 - __builtin_clzll(occupied)].first_;
        }
        limit = word * 64;
    }
    return nullptr;
}

/**
 * @brief Detaches a thread when it is linked into a ready queue.
 * @param thread Thread being parked, leased or reprioritized.
 */
void RemoveReadyThread(Thread& thread) noexcept {
    const unsigned priority = thread.priority_;
    ReadyQueue&    queue    = g_ready[priority];
    if (thread.ready_previous_ != nullptr) {
        thread.ready_previous_->ready_next_ = thread.ready_next_;
    } else if (queue.first_ == &thread) {
        queue.first_ = thread.ready_next_;
    } else {
        return;
    }

    if (thread.ready_next_ != nullptr) {
        thread.ready_next_->ready_previous_ = thread.ready_previous_;
    } else {
        queue.last_ = thread.ready_previous_;
    }
    if (queue.first_ == nullptr) {
        g_nonempty[priority / 64] &= ~(uint64_t{1} << (priority % 64));
    }
    thread.ready_previous_ = nullptr;
    thread.ready_next_     = nullptr;
}

/**
 * @brief Publishes a newly initialized context in its owning process.
 * @param thread Thread with a stable owning process and an unused slot.
 */
void LinkProcessThread(Thread& thread) noexcept {
    Process& process     = *thread.process_;
    thread.process_next_ = process.threads_;
    if (process.threads_ != nullptr) {
        process.threads_->process_previous_ = &thread;
    }
    process.threads_ = &thread;
}

/**
 * @brief Removes a context from its process before its slot can be reused.
 * @param thread Published context being released.
 */
void UnlinkProcessThread(Thread& thread) noexcept {
    if (thread.process_previous_ != nullptr) {
        thread.process_previous_->process_next_ = thread.process_next_;
    } else {
        thread.process_->threads_ = thread.process_next_;
    }
    if (thread.process_next_ != nullptr) {
        thread.process_next_->process_previous_ = thread.process_previous_;
    }
    thread.process_previous_ = nullptr;
    thread.process_next_     = nullptr;
}

}  // namespace

/**
 * @brief Sets the wakeup credit after discovering the hardware counter frequency.
 * @param wakeCredit Maximum wakeup credit in counter ticks.
 */
void InitializeFairScheduling(uint64_t wakeCredit) noexcept {
    g_wakeCredit = wakeCredit;
}

/**
 * @brief Charges ordinary threads for elapsed CPU time and reorders them when necessary.
 * @param thread Thread that completed all or part of a slice.
 * @param elapsed Number of counter ticks to charge.
 */
void ChargeRuntime(Thread& thread, uint64_t elapsed) noexcept {
    if (thread.priority_ != 0) {
        return;
    }
    thread.virtual_runtime_ += elapsed;
    if (thread.ready_next_ != nullptr &&
        thread.ready_next_->virtual_runtime_ <= thread.virtual_runtime_) {
        RemoveReadyThread(thread);
        RefreshReadyThread(thread);
    }
}

/**
 * @brief Updates the monotonic floor from eligible ordinary threads and running leases.
 * @param workerFloor Smallest saved virtual runtime on secondary CPUs, or UINT64_MAX.
 */
void AdvanceFairClock(uint64_t workerFloor) noexcept {
    const Thread* first = g_ready[0].first_;
    if (first != nullptr && first->virtual_runtime_ < workerFloor) {
        workerFloor = first->virtual_runtime_;
    }
    if (workerFloor != UINT64_MAX && workerFloor > g_fairClock) {
        g_fairClock = workerFloor;
    }
}

/**
 * @brief Moves the caller behind a runnable peer at the same priority on voluntary yield.
 * @param thread Caller whose current priority is retained.
 */
void YieldReadyThread(Thread& thread) noexcept {
    if (thread.priority_ != 0) {
        RotateReadyThread(thread);
    } else if (g_ready[0].first_ == &thread && thread.ready_next_ != nullptr) {
        ChargeRuntime(thread, thread.ready_next_->virtual_runtime_ - thread.virtual_runtime_);
    }
}

/**
 * @brief Updates scheduler state and its ready and wait queues together.
 * @param thread Thread being scheduled or parked.
 * @param state New scheduler state.
 */
void SetThreadState(Thread& thread, ThreadState state) noexcept {
    if (thread.wait_queue_ != nullptr) {
        RemoveQueuedWait(thread);
    }
    if ((state == ThreadState::FREE || state == ThreadState::ZOMBIE) && thread.futex_mask_ != 0) {
        RemoveFutexWait(thread);
    }
    if (thread.state_ != state) {
        if (state == ThreadState::FREE) {
            UnlinkProcessThread(thread);
        } else if (thread.state_ == ThreadState::FREE) {
            LinkProcessThread(thread);
            thread.virtual_runtime_ = g_fairClock;
        }
        thread.state_ = state;
    }
    if (thread.deadline_ != 0 || thread.deadline_index_ != 0) {
        UpdateWaitDeadline(thread);
    }
    RefreshReadyThread(thread);
}

/**
 * @brief Inserts newly eligible threads, keeping an existing member's position.
 * @param thread Thread whose state or CPU ownership changed.
 */
void RefreshReadyThread(Thread& thread) noexcept {
    if (thread.state_ != ThreadState::RUNNABLE || thread.leased_cpu_ != 0 ||
        thread.process_->stopped_) {
        RemoveReadyThread(thread);
        return;
    }

    const unsigned priority = thread.priority_;
    ReadyQueue&    queue    = g_ready[priority];
    if (thread.ready_previous_ != nullptr || queue.first_ == &thread) {
        return;
    }
    if (priority == 0) {
        const uint64_t floor = g_fairClock > g_wakeCredit ? g_fairClock - g_wakeCredit : 0;
        if (thread.virtual_runtime_ < floor) {
            thread.virtual_runtime_ = floor;
        }
    }
    Thread* previous =
        priority == 0 ? FairPredecessor(queue, thread.virtual_runtime_) : queue.last_;
    Thread* next           = previous == nullptr ? queue.first_ : previous->ready_next_;
    thread.ready_previous_ = previous;
    thread.ready_next_     = next;
    if (previous != nullptr) {
        previous->ready_next_ = &thread;
    } else {
        queue.first_ = &thread;
        g_nonempty[priority / 64] |= uint64_t{1} << (priority % 64);
    }
    if (next != nullptr) {
        next->ready_previous_ = &thread;
    } else {
        queue.last_ = &thread;
    }
}

/**
 * @brief Moves the thread to its new priority without invalidating its saved state.
 * @param thread Thread receiving a new priority.
 * @param priority Zero for ordinary scheduling or an eligible round-robin priority.
 */
void SetThreadPriority(Thread& thread, unsigned priority) noexcept {
    if (thread.priority_ != priority) {
        RemoveReadyThread(thread);
        thread.priority_ = priority;
        if (priority == 0 && thread.virtual_runtime_ < g_fairClock) {
            thread.virtual_runtime_ = g_fairClock;
        }
        RefreshReadyThread(thread);
    }
}

/**
 * @brief Rotates a ready thread behind its equally ranked peers.
 * @param thread Thread whose slice ended or which yielded.
 */
void RotateReadyThread(Thread& thread) noexcept {
    if (thread.ready_next_ != nullptr &&
        (thread.priority_ != 0 ||
         thread.ready_next_->virtual_runtime_ == thread.virtual_runtime_)) {
        RemoveReadyThread(thread);
        RefreshReadyThread(thread);
    }
}

/**
 * @brief Looks up the first queued thread at the highest occupied priority.
 * @return Borrowed ready thread or null.
 */
Thread* FirstReadyThread() noexcept {
    return FindReadyBelow(Abi::kSchedMaximumPriority + 1);
}

/**
 * @brief Continues in FIFO order, then visits the highest occupied lower priority.
 * @param thread A thread still in the ready queues.
 * @return Next candidate or null.
 */
Thread* NextReadyThread(const Thread& thread) noexcept {
    return thread.ready_next_ != nullptr ? thread.ready_next_ : FindReadyBelow(thread.priority_);
}

}  // namespace XOS::MiniOS::Detail
