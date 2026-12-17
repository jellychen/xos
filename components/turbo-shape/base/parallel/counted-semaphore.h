/**
 * @file counted-semaphore.h
 * @brief Counts available permits and wakes one waiter per release.
 */

#ifndef TS_BASE_PARALLEL_COUNTED_SEMAPHORE_H
#define TS_BASE_PARALLEL_COUNTED_SEMAPHORE_H

#include "base/require.h"
#include "base/containers/noncopyable.h"

namespace XOS::TS::Base::Concurrence {

/**
 * @brief Counts available permits and wakes one waiter per release.
 */
class CountedSemaphore final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the counted semaphore from the supplied parameters.
     * @param count Initial number of permits, including zero.
     * @throws std::invalid_argument When the initial permit count is negative.
     */
    CountedSemaphore(int count);

    /**
     * @brief Releases one permit and wakes one waiter for every signal.
     */
    void Signal();

    /**
     * @brief Waits for and consumes exactly one permit.
     */
    void Wait();

private:

    /**
     * @brief Number of stored elements.
     */
    int count_ = 0;

    /**
     * @brief Mutex.
     */
    mutable std::mutex mutex_;

    /**
     * @brief Condition.
     */
    std::condition_variable condition_;
};

}

#endif
