/**
 * @file cluster.cc
 * @brief Owns explicitly addressed execution slots with FIFO processing.
 */

#include "cluster.h"

namespace XOS::TS::Base::Concurrence {

/**
 * @brief Initializes the thread cluster from the supplied parameters.
 * @param count Requested slots, zero for hardware concurrency and one in serial builds.
 */
ThreadCluster::ThreadCluster(size_t count) {
#ifdef TS_SERIAL
    count = 1;
#else
    if (0 == count) {
        count = std::max(1u, std::thread::hardware_concurrency());
    }
#endif

    thread_count_ = count;
    threads_.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        threads_.emplace_back(ClusterParalleller::New());
    }
}

/**
 * @brief Retrieves the default of the thread cluster.
 * @return Borrowed default reference, valid while the underlying storage is unchanged.
 */
ThreadCluster& ThreadCluster::Default() {
    static ThreadCluster instance;
    return instance;
}

/**
 * @brief Reports the number of threads.
 * @return Number of threads in the active range.
 */
size_t ThreadCluster::ThreadsCount() const {
    return thread_count_;
}

/**
 * @brief Executes the requested operation.
 * @param slot Zero-based execution slot.
 * @param runnable Work item submitted to the scheduler.
 * @return True on success, false if the input or operation is invalid.
 */
bool ThreadCluster::Run(int slot, const std::function<void()>& runnable) {
    if (slot < 0 || static_cast<size_t>(slot) >= threads_.size() || !runnable) {
        return false;
    }
    return threads_[slot]->Post(runnable);
}

/**
 * @brief Stops submissions to every slot before releasing any worker.
 * @param wait Whether to join workers instead of detaching them.
 * @return True if the requested operation succeeds.
 */
bool ThreadCluster::Exit(bool wait) {
    if (!wait) {
        for (auto& thread : threads_) {
            thread->MarkExit(true);
        }
    } else {
        for (auto& thread : threads_) {
            thread->MarkExit(false);
        }

        for (auto& thread : threads_) {
            thread->Exit(true);
        }
    }

    return true;
}

/**
 * @brief Joins active slots and safely ignores slots already detached by Exit.
 */
ThreadCluster::~ThreadCluster() {
    Exit(true);
}

}
