/**
 * @file counted-semaphore.cc
 * @brief Counts available permits and wakes one waiter per release.
 */

#include "counted-semaphore.h"

namespace XOS::TS::Base::Concurrence {

/**
 * @brief Initializes the counted semaphore from the supplied parameters.
 * @param count Initial number of permits, including zero.
 * @throws std::invalid_argument When the initial permit count is negative.
 */
CountedSemaphore::CountedSemaphore(int count) : count_(count) {
    if (count < 0) {
        throw std::invalid_argument("Negative semaphore count");
    }
}

/**
 * @brief Releases one permit and wakes one waiter for every signal.
 */
void CountedSemaphore::Signal() {
    const std::unique_lock<std::mutex> lock(mutex_);
    ++count_;
    condition_.notify_one();
}

/**
 * @brief Waits for and consumes exactly one permit.
 */
void CountedSemaphore::Wait() {
    std::unique_lock<std::mutex> lock(mutex_);
    while (count_ == 0) {
        condition_.wait(lock);
    }
    --count_;
}

}
