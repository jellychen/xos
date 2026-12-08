/**
 * @file deadline-queue.cc
 * @brief Indexed min-heap of timed waits owned by the boot CPU.
 */

#include "process/deadline-queue.h"

#include "process/thread.h"

namespace XOS::MiniOS::Detail {
namespace {

// The heap uses boot-time storage. A thread keeps its one-based index for direct removal.
constinit Thread** g_waiters = nullptr;
constinit unsigned g_count   = 0;

/**
 * @brief Places an entry, keeping its index in sync with the heap.
 * @param index Zero-based heap position.
 * @param thread Entry moved into that position.
 */
void PlaceWaiter(unsigned index, Thread& thread) noexcept {
    g_waiters[index]       = &thread;
    thread.deadline_index_ = index + 1;
}

/**
 * @brief Restores deadline order by moving an entry toward the root.
 * @param index Entry's initial position.
 * @param thread Inserting or replacing entry.
 */
void SiftUp(unsigned index, Thread& thread) noexcept {
    while (index != 0) {
        const unsigned parent = (index - 1) / 2;
        if (g_waiters[parent]->deadline_ <= thread.deadline_) {
            break;
        }
        PlaceWaiter(index, *g_waiters[parent]);
        index = parent;
    }
    PlaceWaiter(index, thread);
}

/**
 * @brief Restores deadline order by promoting the earlier child into each vacated position.
 * @param index Initial hole to fill.
 * @param thread Entry from the former last position.
 */
void SiftDown(unsigned index, Thread& thread) noexcept {
    while (index < g_count / 2) {
        unsigned child = index * 2 + 1;
        if (child + 1 < g_count && g_waiters[child + 1]->deadline_ < g_waiters[child]->deadline_) {
            ++child;
        }
        if (thread.deadline_ <= g_waiters[child]->deadline_) {
            break;
        }
        PlaceWaiter(index, *g_waiters[child]);
        index = child;
    }
    PlaceWaiter(index, thread);
}

/**
 * @brief Removes a known waiter in logarithmic time, including non-root cancellations.
 * @param thread Thread with a live heap index.
 */
void RemoveWaiter(Thread& thread) noexcept {
    const unsigned index   = thread.deadline_index_ - 1;
    thread.deadline_index_ = 0;
    const unsigned last    = --g_count;
    if (index == last) {
        return;
    }

    // The final entry can belong above or below the hole after an arbitrary removal.
    Thread& replacement = *g_waiters[last];
    if (index != 0 && replacement.deadline_ < g_waiters[(index - 1) / 2]->deadline_) {
        SiftUp(index, replacement);
    } else {
        SiftDown(index, replacement);
    }
}

}  // namespace

/**
 * @brief Records the stable backing array allocated with the thread table.
 * @param storage Array with room for one pointer per scheduler thread slot.
 */
void InitializeDeadlines(Thread** storage) noexcept {
    g_waiters = storage;
}

/**
 * @brief Inserts or cancels a timed wait without searching other scheduler slots.
 * @param thread Thread after a state transition.
 */
void UpdateWaitDeadline(Thread& thread) noexcept {
    const bool timed =
        thread.deadline_ != 0 &&
        (thread.state_ == ThreadState::IO || thread.state_ == ThreadState::SLEEP ||
         thread.state_ == ThreadState::FUTEX || thread.state_ == ThreadState::SIGNAL_WAIT);
    if (timed && thread.deadline_index_ == 0) {
        SiftUp(g_count++, thread);
    } else if (!timed && thread.deadline_index_ != 0) {
        RemoveWaiter(thread);
    }
}

/**
 * @brief Reads the earliest deadline without walking either the heap or the thread table.
 * @return Earliest waiter or null while the queue is empty.
 */
Thread* NextTimedWaiter() noexcept {
    return g_count == 0 ? nullptr : g_waiters[0];
}

}  // namespace XOS::MiniOS::Detail
