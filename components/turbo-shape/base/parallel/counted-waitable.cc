/**
 * @file counted-waitable.cc
 * @brief Releases all waiters when the last outstanding task completes.
 */

#include "counted-waitable.h"

namespace XOS::TS::Base::Concurrence {

/**
 * @brief Initializes the counted waitable from the supplied parameters.
 * @param count Number of entries to process.
 */
CountedWaitable::CountedWaitable(size_t count) : count_(count) {
}

/**
 * @brief Wakes a thread waiting for work or completion.
 */
void CountedWaitable::Signal() {
    const std::unique_lock<std::mutex> lock(mutex_);
    if (count_ && --count_ == 0) {
        condition_.notify_all();
    }
}

/**
 * @brief Waits for outstanding work to complete.
 */
void CountedWaitable::Wait() {
    std::unique_lock<std::mutex> lock(mutex_);
    while (count_ != 0) {
        condition_.wait(lock);
    }
}

}
