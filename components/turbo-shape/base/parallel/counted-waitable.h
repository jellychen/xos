/**
 * @file counted-waitable.h
 * @brief Releases all waiters when the last outstanding task completes.
 */

#ifndef TS_BASE_PARALLEL_COUNTED_WAITABLE_H
#define TS_BASE_PARALLEL_COUNTED_WAITABLE_H

#include "base/require.h"
#include "base/containers/noncopyable.h"

namespace XOS::TS::Base::Concurrence {

/**
 * @brief Releases all waiters when the last outstanding task completes.
 */
class CountedWaitable final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the counted waitable from the supplied parameters.
     * @param count Number of entries to process.
     */
    CountedWaitable(size_t count);

    /**
     * @brief Wakes a thread waiting for work or completion.
     */
    void Signal();

    /**
     * @brief Waits for outstanding work to complete.
     */
    void Wait();

private:

    /**
     * @brief Number of stored elements.
     */
    size_t count_ = 0;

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
