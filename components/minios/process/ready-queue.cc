/**
 * @file ready-queue.cc
 * @brief Priority-indexed round-robin queues with constant-time membership updates.
 */

#include "process/ready-queue.h"

#include "process/deadline-queue.h"
#include "process/futex.h"
#include "process/wait-queue.h"
#include "process/task.h"

namespace XOS::MiniOS::Detail {
namespace {

/**
 * @brief Intrusive FIFO for the ready threads at one priority.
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
        }
        thread.state_ = state;
    }
    if (thread.deadline_ != 0 || thread.deadline_index_ != 0) {
        UpdateWaitDeadline(thread);
    }
    RefreshReadyThread(thread);
}

/**
 * @brief Adds eligible threads to the tail, keeping an existing thread's queue position.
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
    thread.ready_previous_ = queue.last_;
    if (queue.last_ != nullptr) {
        queue.last_->ready_next_ = &thread;
    } else {
        queue.first_ = &thread;
        g_nonempty[priority / 64] |= uint64_t{1} << (priority % 64);
    }
    queue.last_ = &thread;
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
        RefreshReadyThread(thread);
    }
}

/**
 * @brief Rotates a ready thread behind its equally ranked peers.
 * @param thread Thread whose slice ended or which yielded.
 */
void RotateReadyThread(Thread& thread) noexcept {
    if (thread.ready_next_ != nullptr) {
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
