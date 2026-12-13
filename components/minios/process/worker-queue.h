/**
 * @file worker-queue.h
 * @brief Exclusive FIFO of ordinary contexts sharing a worker dispatch interval.
 */

#ifndef MINIOS_PROCESS_WORKER_QUEUE_H
#define MINIOS_PROCESS_WORKER_QUEUE_H

#include "process/thread.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Keeps runnable contexts in their existing slots during local time slicing.
 * @details The boot scheduler builds and drains the queue. Between release and completion
 * only the assigned worker may access the links or the borrowed register banks.
 */
class WorkerQueue {
public:

    /**
     * @brief Appends a context whose global ready links are detached.
     * @param thread Borrowed thread retained until Pop returns it.
     */
    void Push(Thread& thread) noexcept {
        thread.next_slice_ = nullptr;
        if (last_) {
            last_->next_slice_ = &thread;
        } else {
            first_ = &thread;
        }
        last_ = &thread;
        ++count_;
    }

    /**
     * @brief Removes the oldest local context during collection.
     * @return Detached thread or null if the queue is empty.
     */
    [[nodiscard]] Thread* Pop() noexcept {
        Thread* thread = first_;
        if (thread) {
            first_              = thread->next_slice_;
            thread->next_slice_ = nullptr;
            if (!first_) {
                last_ = nullptr;
            }
            --count_;
        }
        return thread;
    }

    /**
     * @brief Detaches the oldest waiting peer without disturbing the active register bank.
     * @pre The owner holds at least two ordinary threads.
     * @return Context ready to transfer to an idle worker.
     */
    [[nodiscard]] Thread& TakePeer() noexcept {
        Thread* peer        = first_->next_slice_;
        first_->next_slice_ = peer->next_slice_;
        if (peer == last_) {
            last_ = first_;
        }
        peer->next_slice_ = nullptr;
        --count_;
        return *peer;
    }

    /**
     * @brief Moves the current thread behind its peers on expiry or voluntary yield.
     * @pre At least two runnable contexts are assigned.
     */
    void Rotate() noexcept {
        last_->next_slice_ = first_;
        last_              = first_;
        first_             = first_->next_slice_;
        last_->next_slice_ = nullptr;
    }

    /**
     * @brief Borrows the executing thread of a nonempty queue.
     * @return Current thread, owned by this worker until completion.
     */
    [[nodiscard]] Thread& Current() const noexcept {
        return *first_;
    }

    /**
     * @brief Counts assigned contexts including the running thread.
     * @return Queue length, zero when idle.
     */
    [[nodiscard]] unsigned Size() const noexcept {
        return count_;
    }

private:

    /**
     * @brief Intrusive endpoints and number of live entries.
     */
    Thread* first_;

    /**
     * @brief Last runnable thread assigned to this worker.
     */
    Thread* last_;

    /**
     * @brief Number of threads available to this worker.
     */
    unsigned count_;
};

}  // namespace XOS::MiniOS::Detail

#endif
